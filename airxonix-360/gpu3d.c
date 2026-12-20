#include "gpu3d.h"
#include "presentation.h"

#include <stddef.h>

#include "airxonix_shaders.h"

#include <xsdk/gpu.h>
#include <xsdk/log.h>

#include <stdlib.h>
#include <string.h>

enum { VERTEX_LIMIT = 393216, DRAW_LIMIT = 2048, TEXTURE_LIMIT = 56, COMMAND_BYTES = 2 * 1024 * 1024 };
enum BlendMode { OPAQUE, TRANSLUCENT, ADDITIVE, MULTIPLY, PREMULTIPLIED, BLEND_COUNT };
enum DepthMode { DEPTH_OFF, DEPTH_READ, DEPTH_WRITE, DEPTH_COUNT };

struct Vertex {
    float position[4];
    float color[4];
    float uv[2];
};

struct Draw {
    struct AxTexture source;
    unsigned first, count;
    enum BlendMode blend;
    enum DepthMode depth;
    bool shadow, clamp;
};

static struct {
    struct Vertex vertices[VERTEX_LIMIT];
    struct Draw draws[DRAW_LIMIT];
    struct {
        const uint8_t *source;
        XsdkTexture texture;
    } textures[TEXTURE_LIMIT];
    unsigned vertex_count, draw_count, texture_count;
    bool overflow;
    float clear[4];
    volatile uint32_t *stream;
    XsdkCommandBuffer commands;
    XsdkShader vertex, pixel, shadow;
    XsdkSamplerState wrap, clamp;
    XsdkBlendState blend[BLEND_COUNT];
    XsdkDepthStencilState depth[DEPTH_COUNT];
} gpu;

static XsdkTiling tiling = {
    .samples = 2,
    .targets = {{ .format = XSDK_TARGET_8_8_8_8 }}, .count = 1, .depth = true
};

static const XsdkTexture *load_texture(struct AxTexture source)
{
    for (unsigned i = 0; i < gpu.texture_count; ++i)
        if (gpu.textures[i].source == source.pixels)
            return &gpu.textures[i].texture;
    if (gpu.texture_count == TEXTURE_LIMIT)
        return NULL;
    unsigned width = source.pixels ? source.width : 1;
    unsigned height = source.pixels ? source.height : 1;
    uint32_t *pixels = source.argb ? NULL : malloc(width * height * sizeof(*pixels));
    if (!source.argb && !pixels)
        return NULL;
    unsigned slot = gpu.texture_count;
    XsdkTexture *texture = &gpu.textures[slot].texture;
    if (xsdk_texture_create(texture, XSDK_FORMAT_A8R8G8B8, width, height, 1, true) != STATUS_SUCCESS) {
        free(pixels);
        return NULL;
    }
    if (pixels && source.pixels) {
        for (unsigned i = 0; i < width * height; ++i) {
            unsigned bits = source.pixels[i * 2] | ((unsigned)source.pixels[i * 2 + 1] << 8);
            unsigned red = ((bits >> 8) & 248) | (bits >> 13);
            unsigned green = ((bits >> 3) & 252) | ((bits >> 9) & 3);
            unsigned blue = ((bits & 31) << 3) | ((bits >> 2) & 7);
            pixels[i] = 0xff000000u | (red << 16) | (green << 8) | blue;
        }
    } else if (pixels) {
        pixels[0] = 0xffffffffu;
    }
    xsdk_texture_upload(texture, 0, source.argb ? source.pixels : (const uint8_t *)pixels,
                        width * sizeof(*pixels));
    xsdk_gpu_invalidate(texture->address, texture->size_bytes);
    free(pixels);
    gpu.textures[slot].source = source.pixels;
    ++gpu.texture_count;
    return texture;
}

bool ax_gpu_initialize(unsigned width, unsigned height)
{
    tiling.width = width;
    tiling.height = height;
    static const XsdkVertexElement layout[] = {
        {.usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = offsetof(struct Vertex, position)},
        {.usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = offsetof(struct Vertex, color)},
        {.usage = XSDK_USAGE_TEXCOORD, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = offsetof(struct Vertex, uv)}
    };
    if (xsdk_shader_load(&gpu.vertex, frame_vert.container, frame_vert.container_bytes) != STATUS_SUCCESS ||
        xsdk_shader_load(&gpu.pixel, frame_frag.container, frame_frag.container_bytes) != STATUS_SUCCESS ||
        xsdk_shader_load(&gpu.shadow, shadow_frag.container, shadow_frag.container_bytes) != STATUS_SUCCESS ||
        xsdk_shader_set_vertex_layout(&gpu.vertex, layout, sizeof(layout) / sizeof(*layout),
                                      (const uint32_t[]){sizeof(struct Vertex)}) != STATUS_SUCCESS ||
        xsdk_gpu_command_buffer_create(&gpu.commands, COMMAND_BYTES / 4) != STATUS_SUCCESS)
        return false;
    gpu.stream = xsdk_gpu_alloc(sizeof(gpu.vertices));
    if (!gpu.stream || !load_texture((struct AxTexture){0}))
        return false;
    XsdkSampler sampler = {
        .mag_filter = XSDK_FILTER_LINEAR, .min_filter = XSDK_FILTER_LINEAR,
        .address_u = XSDK_ADDRESS_WRAP, .address_v = XSDK_ADDRESS_WRAP
    };
    xsdk_texture_sampler_state(&gpu.wrap, &sampler);
    sampler.address_u = sampler.address_v = XSDK_ADDRESS_CLAMP;
    xsdk_texture_sampler_state(&gpu.clamp, &sampler);
    for (unsigned i = 0; i < DEPTH_COUNT; ++i) {
        XsdkDepthStencil depth = {.depth_test = i != DEPTH_OFF, .depth_write = i == DEPTH_WRITE,
                                   .depth_compare = XSDK_COMPARE_LESS_EQUAL};
        xsdk_gpu_depth_stencil_state(&gpu.depth[i], &depth);
    }
    static const unsigned source[] = {XSDK_BLEND_ONE, XSDK_BLEND_SRC_ALPHA, XSDK_BLEND_SRC_ALPHA,
                                      XSDK_BLEND_ZERO, XSDK_BLEND_ONE};
    static const unsigned dest[] = {XSDK_BLEND_ZERO, XSDK_BLEND_ONE_MINUS_SRC_ALPHA, XSDK_BLEND_ONE,
                                    XSDK_BLEND_SRC_COLOR, XSDK_BLEND_ONE_MINUS_SRC_ALPHA};
    for (unsigned i = 0; i < BLEND_COUNT; ++i) {
        XsdkBlend blend = {.color_source = source[i], .color_dest = dest[i],
                           .alpha_source = XSDK_BLEND_ZERO, .alpha_dest = XSDK_BLEND_ONE,
                           .write_mask = XSDK_WRITE_RED | XSDK_WRITE_GREEN | XSDK_WRITE_BLUE};
        xsdk_gpu_blend_state(&gpu.blend[i], &blend);
    }
    xsdk_log_write("AirXonix: native %ux%u render target, %u samples, %u eDRAM bands",
                   tiling.width, tiling.height, tiling.samples, xsdk_gpu_tiling_bands(&tiling));
    return true;
}

void ax_gpu_shutdown(void)
{
    for (unsigned i = 0; i < gpu.texture_count; ++i)
        xsdk_texture_free(&gpu.textures[i].texture);
    if (gpu.stream)
        xsdk_gpu_free(gpu.stream);
    if (gpu.commands.dwords)
        xsdk_gpu_command_buffer_free(&gpu.commands);
    xsdk_shader_free(&gpu.shadow);
    xsdk_shader_free(&gpu.pixel);
    xsdk_shader_free(&gpu.vertex);
}

void ax_gpu_begin(uint32_t background)
{
    gpu.vertex_count = gpu.draw_count = 0;
    gpu.overflow = false;
    gpu.clear[0] = ((background >> 16) & 255) / 255.0f;
    gpu.clear[1] = ((background >> 8) & 255) / 255.0f;
    gpu.clear[2] = (background & 255) / 255.0f;
    gpu.clear[3] = 1;
}

static void append(const struct Vertex *vertices, unsigned count, struct AxTexture texture,
                   enum BlendMode blend, enum DepthMode depth, bool shadow, bool clamp)
{
    if (gpu.vertex_count + count > VERTEX_LIMIT || gpu.draw_count == DRAW_LIMIT) {
        gpu.overflow = true;
        return;
    }
    struct Draw *draw = gpu.draw_count ? &gpu.draws[gpu.draw_count - 1] : NULL;
    if (!draw || draw->source.pixels != texture.pixels || draw->blend != blend ||
        draw->depth != depth || draw->shadow != shadow || draw->clamp != clamp || draw->count + count > 65535) {
        draw = &gpu.draws[gpu.draw_count++];
        *draw = (struct Draw){texture, gpu.vertex_count, 0, blend, depth, shadow, clamp};
    }
    memcpy(gpu.vertices + gpu.vertex_count, vertices, count * sizeof(*vertices));
    gpu.vertex_count += count;
    draw->count += count;
}

static struct Vertex vertex_at(struct AxProjectedVertex p, uint32_t tint, float opacity, bool foreground)
{
    float w = 1.0f / p.inverse_z;
    float x = p.x * (2.0f / AX_RENDER_WIDTH) - 1;
    float y = 1 - p.y * (2.0f / AX_RENDER_HEIGHT);
    float z = foreground ? 0.24f * w - 0.0018f : 0.999f * w - 0.006f;
    float light = p.light * w / 255.0f;
    return (struct Vertex){{x*w,y*w,z,w},
        {((tint >> 16) & 255)*light,((tint >> 8) & 255)*light,(tint & 255)*light,opacity},
        {p.u*w,p.v*w}};
}

void ax_gpu_triangle(struct AxProjectedVertex a, struct AxProjectedVertex b, struct AxProjectedVertex c,
                     const struct AxMaterial *material, bool foreground)
{
    if ((a.x < 0 && b.x < 0 && c.x < 0) || (a.x > AX_RENDER_WIDTH && b.x > AX_RENDER_WIDTH && c.x > AX_RENDER_WIDTH) ||
        (a.y < 0 && b.y < 0 && c.y < 0) || (a.y > AX_RENDER_HEIGHT && b.y > AX_RENDER_HEIGHT && c.y > AX_RENDER_HEIGHT))
        return;
    float opacity = material->opacity / 255.0f;
    const struct Vertex vertices[] = {
        vertex_at(a, material->color, opacity, foreground),
        vertex_at(b, material->color, opacity, foreground),
        vertex_at(c, material->color, opacity, foreground)
    };
    enum BlendMode blend = material->additive ? ADDITIVE :
        material->opacity == 255 && !material->radial_mask ? OPAQUE : TRANSLUCENT;
    append(vertices, 3, material->texture, blend, material->write_depth ? DEPTH_WRITE : DEPTH_READ,
           material->radial_mask, false);
}

static void screen_quad(struct AxTexture texture, float left, float top, float right, float bottom,
                        float u0, float v0, float u1, float v1, float r, float g, float b,
                        enum BlendMode blend, bool clamp)
{
    const struct Vertex a = {{left, top,0,1},{r,g,b,1},{u0,v0}};
    const struct Vertex c = {{right,bottom,0,1},{r,g,b,1},{u1,v1}};
    const struct Vertex d = {{left, bottom,0,1},{r,g,b,1},{u0,v1}};
    const struct Vertex e = {{right,top,0,1},{r,g,b,1},{u1,v0}};
    const struct Vertex vertices[] = {a,e,c,a,c,d};
    append(vertices, 6, texture, blend, DEPTH_OFF, false, clamp);
}

void ax_gpu_grade(float red, float green, float blue)
{
    screen_quad((struct AxTexture){0}, -1, 1, 1, -1, 0, 0, 1, 1, red, green, blue, MULTIPLY, true);
}

void ax_gpu_bitmap(struct AxTexture texture, int x, int y, int width, int height,
                   float u0, float v0, float u1, float v1, uint32_t tint, bool wrap)
{
    const float sx = 2.0f / AX_WIDTH, sy = 2.0f / AX_HEIGHT;
    screen_quad(texture, x * sx - 1, 1 - y * sy, (x + width) * sx - 1, 1 - (y + height) * sy,
                u0, v0, u1, v1, ((tint >> 16) & 255) / 255.0f, ((tint >> 8) & 255) / 255.0f,
                (tint & 255) / 255.0f, PREMULTIPLIED, !wrap);
}

bool ax_gpu_render(const XsdkTexture *output)
{
    if (gpu.overflow)
        return false;
    const XsdkTexture *textures[DRAW_LIMIT];
    for (unsigned i = 0; i < gpu.draw_count; ++i) {
        textures[i] = load_texture(gpu.draws[i].source);
        if (!textures[i])
            return false;
    }
    unsigned bytes = gpu.vertex_count * sizeof(struct Vertex);
    for (unsigned i = 0; i < bytes / 4; ++i) {
        uint32_t word;
        memcpy(&word, (const uint8_t *)gpu.vertices + i * 4, sizeof(word));
        gpu.stream[i] = word;
    }
    uint32_t address = xsdk_gpu_address(gpu.stream);
    xsdk_gpu_invalidate(address, bytes);

    xsdk_gpu_set_depth_clear(1, 0);
    if (xsdk_gpu_begin_tiles(&tiling, &gpu.commands) != STATUS_SUCCESS)
        return false;
    const XsdkShader *current = NULL;
    for (unsigned i = 0; i < gpu.draw_count; ++i) {
        const struct Draw *draw = &gpu.draws[i];
        const XsdkShader *shader = draw->shadow ? &gpu.shadow : &gpu.pixel;
        if (shader != current) {
            xsdk_gpu_set_shaders(&gpu.vertex, shader);
            xsdk_built_shader_set_literals(&frame_vert);
            xsdk_built_shader_set_literals(draw->shadow ? &shadow_frag : &frame_frag);
            current = shader;
        }
        xsdk_gpu_set_depth_stencil(&gpu.depth[draw->depth]);
        xsdk_gpu_set_blend(&gpu.blend[draw->blend]);
        if (!draw->shadow)
            xsdk_gpu_set_texture(FRAME_FRAG_SAMPLER_0_0, textures[i],
                                 draw->clamp ? &gpu.clamp : &gpu.wrap);
        xsdk_gpu_set_vertices(0, address + draw->first * sizeof(struct Vertex), draw->count * sizeof(struct Vertex));
        xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, draw->count);
    }
    XsdkTileResolve resolve = {.texture = output, .clear_rgba = {gpu.clear[0],gpu.clear[1],gpu.clear[2],1}};
    return xsdk_gpu_end_tiles(&resolve, 1) == STATUS_SUCCESS;
}
