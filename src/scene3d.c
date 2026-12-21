#include "scene3d.h"

#include "audio.h"
#include "presentation.h"
#include "raster3d.h"
#include "storage.h"
#include "wire.h"

#include <math.h>
#include <string.h>

#define TAG(a,b,c,d) AX_TAG(a,b,c,d)

enum Model {
    BODY, ROTOR, GLOW, BALL0, BALL1, BALL2, BALL3, MINE, DIGGER, PURSUER, TRAIL, BURNED,
    BONUS0, BONUS1, BONUS2, BONUS3, BONUS4, BONUS5, MENU_NEW, MENU_OPTIONS,
    MENU_SCORES, MENU_HELP, MENU_EXIT, MENU_TITLE, COMPLETE_BANNER, GAME_OVER_BANNER,
    GAME_BANNER, PAUSE_QUIT, PAUSE_SAVE, PAUSE_LOAD, PAUSE_CONTINUE, MODEL_COUNT
};
enum { MODEL_VERTEX_BYTES = 36 };

struct Mesh {
    const uint8_t *vertices;
    const uint8_t *faces;
    unsigned count;
};

struct Placement {
    float x, y, z, angle, scale;
    bool reflected;
};

struct Theme {
    uint32_t sky, open_field, raised;
};

/* Original level textures at program.exe 0x43e498, in slot 1, 0, 2 order. */
static const struct Theme themes[AX_THEMES] = {
    {TAG('0','0','3','4'), TAG('t','s','t','1'), TAG('0','0','5','7')},
    {TAG('v','o','l','3'), TAG('t','s','t','2'), TAG('0','2','1','2')},
    {TAG('s','k','y','7'), TAG('t','s','t','3'), TAG('0','0','0','7')},
    {TAG('v','o','l','9'), TAG('t','s','t','4'), TAG('0','2','1','4')},
    {TAG('s','k','y','3'), TAG('t','s','t','8'), TAG('0','0','4','0')},
    {TAG('v','o','l','2'), TAG('0','2','0','5'), TAG('0','1','1','7')},
    {TAG('s','k','0','2'), TAG('0','2','0','5'), TAG('0','0','3','1')},
    {TAG('v','o','l','0'), TAG('0','2','1','2'), TAG('0','0','4','9')},
    {TAG('s','k','0','1'), TAG('0','0','5','2'), TAG('0','0','5','7')},
    {TAG('v','o','l','4'), TAG('0','1','0','6'), TAG('0','2','1','7')},
    {TAG('s','k','y','7'), TAG('0','0','3','1'), TAG('0','0','4','9')},
    {TAG('s','k','0','1'), TAG('t','s','t','4'), TAG('0','1','1','7')}
};

static const float cell_width = 0.003125f;
static const float glass_height = 0.008f;
/* 0x40bc90 uses half the viewport width. Keep the 4:3 projection on 16:9. */
static const float gameplay_focal = AX_RENDER_HEIGHT * (2.0f / 3.0f);
static struct AxRaster frame;
static struct Mesh models[MODEL_COUNT];
static uint8_t game_atlas[256 * 256 * 2];
enum { UI_ATLAS_SIZE = 256 * AX_UI_SCALE };
static uint8_t menu_atlas[UI_ATLAS_SIZE * UI_ATLAS_SIZE * 4];
static uint8_t label_atlas[UI_ATLAS_SIZE * UI_ATLAS_SIZE * 4];

static uint8_t mesh_pack[85012];

static float read_float(const uint8_t *bytes)
{
    uint32_t bits = ax_read_le32(bytes);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static bool read_models(void)
{
    if (!ax_asset_read("game:\\assets\\art\\meshes.axm", mesh_pack, sizeof(mesh_pack)))
        return false;
    const uint8_t *source = mesh_pack;
    const uint8_t *end = mesh_pack + sizeof(mesh_pack);
    if (memcmp(source, "AXM2", 4) != 0 ||
        ax_read_le32(source + 4) != MODEL_COUNT)
        return false;
    source += 8;
    for (unsigned model = 0; model < MODEL_COUNT; ++model) {
        if (end - source < 4)
            return false;
        unsigned count = ax_read_le32(source);
        source += 4;
        if (count < 3 || count > 2048 || (size_t)(end - source) < count * MODEL_VERTEX_BYTES)
            return false;
        const uint8_t *vertices = source;
        bool nonzero = false;
        for (unsigned vertex = 0; vertex < count; ++vertex) {
            for (unsigned i = 0; i < MODEL_VERTEX_BYTES / 4; ++i) {
                float coordinate = read_float(source + vertex * MODEL_VERTEX_BYTES + i * 4);
                if (!isfinite(coordinate) || fabsf(coordinate) > 1024.0f)
                    return false;
                if (i < 3 && coordinate != 0.0f)
                    nonzero = true;
            }
        }
        if (!nonzero)
            return false;
        source += count * MODEL_VERTEX_BYTES;
        models[model] = (struct Mesh){vertices, source, count};
        while (true) {
            if (end - source < 4)
                return false;
            unsigned degree = ax_read_le32(source);
            source += 4;
            if (degree == 0)
                break;
            if (degree < 3 || degree > 64 || (size_t)(end - source) < degree * 4)
                return false;
            for (unsigned i = 0; i < degree; ++i) {
                unsigned vertex = ax_read_le32(source + i * 4);
                if (vertex % 44 || vertex / 44 >= count)
                    return false;
            }
            source += degree * 4;
        }
    }
    return source == end;
}

static bool copy_texture(uint8_t *atlas, uint32_t tag, unsigned x, unsigned y, bool upscaled)
{
    struct AxTexture texture = upscaled ? ax_find_ui_texture(tag) : ax_find_texture(tag);
    unsigned scale = upscaled ? AX_UI_SCALE : 1;
    unsigned size = 256 * scale, stride = upscaled ? 4 : 2;
    x *= scale;
    y *= scale;
    if (!texture.pixels || texture.width > size - x || texture.height > size - y)
        return false;
    for (unsigned row = 0; row < texture.height; ++row)
        memcpy(atlas + ((y + row) * size + x) * stride,
               texture.pixels + row * texture.width * stride, texture.width * stride);
    return true;
}

bool ax_scene_initialize(void)
{
    static const struct { uint32_t tag; unsigned x, y; } shared[] = {
        {TAG('b','a','l','l'), 0, 0}, {TAG('x','o','n','i'), 32, 0},
        {TAG('s','p','e','e'), 0, 32}, {TAG('m','o','n','y'), 32, 32},
    };
    static const struct { uint32_t tag; unsigned x, y; } game[] = {
        {TAG('x','o','n','1'), 0, 224}, {TAG('v','z','r','v'), 240, 32},
        {TAG('c','n','t','2'), 64, 0}, {TAG('h','e','a','r'), 64, 32},
        {TAG('c','l','c','k'), 96, 32}, {TAG('l','e','v','l'), 128, 32},
        {TAG('s','c','o','r'), 192, 32}, {TAG('p','e','r','c'), 216, 32},
        {TAG('i','n','f','$'), 0, 64}, {TAG('i','n','f','t'), 64, 64},
        {TAG('i','n','f','l'), 128, 64}, {TAG('i','n','f','s'), 192, 64},
        {TAG('i','n','f','a'), 0, 112}, {TAG('c','o','m','p'), 128, 88},
        {TAG('g','o','v','e'), 128, 112}, {TAG('g','a','m','e'), 0, 184},
        {TAG('l','v','z','r'), 192, 160},
        {TAG('g','m','0','1'), 0, 136}, {TAG('g','m','0','2'), 128, 136},
        {TAG('g','m','0','3'), 0, 160}, {TAG('g','m','0','4'), 64, 184}
    };
    static const struct { uint32_t tag; unsigned x, y; } menu[] = {
        {TAG('a','a','a','a'), 64, 0}, {TAG('r','r','r','r'), 64, 32},
        {TAG('m','1','0','1'), 128, 0}, {TAG('m','1','0','2'), 128, 24},
        {TAG('m','1','0','3'), 128, 48}, {TAG('m','1','0','4'), 128, 72},
        {TAG('x','o','n','1'), 0, 224}, {TAG('m','1','0','6'), 128, 120}
    };
    if (!read_models())
        return false;
    for (unsigned i = 0; i < sizeof(shared) / sizeof(*shared); ++i)
        if (!copy_texture(game_atlas, shared[i].tag, shared[i].x, shared[i].y, false) ||
            !copy_texture(menu_atlas, shared[i].tag, shared[i].x, shared[i].y, true) ||
            !copy_texture(label_atlas, shared[i].tag, shared[i].x, shared[i].y, true))
            return false;
    for (unsigned i = 0; i < sizeof(game) / sizeof(*game); ++i)
        if (!copy_texture(game_atlas, game[i].tag, game[i].x, game[i].y, false) ||
            !copy_texture(label_atlas, game[i].tag, game[i].x, game[i].y, true))
            return false;
    for (unsigned i = 0; i < sizeof(menu) / sizeof(*menu); ++i)
        if (!copy_texture(menu_atlas, menu[i].tag, menu[i].x, menu[i].y, true))
            return false;
    return true;
}

static struct AxMaterial material(uint32_t texture, uint32_t color, unsigned opacity, bool depth)
{
    return (struct AxMaterial){.texture = ax_find_texture(texture), .color = color,
        .opacity = opacity, .write_depth = depth};
}

static struct AxMaterial actor_material(const uint8_t *atlas, uint32_t color,
                                        unsigned opacity, bool depth, bool additive)
{
    return (struct AxMaterial){.texture = {atlas, 256, 256, false}, .color = color,
        .opacity = opacity, .write_depth = depth, .additive = additive};
}

static void horizontal(float x0, float z0, float x1, float z1, float y, float repeat,
                       float scroll, float light, const struct AxMaterial *surface)
{
    float u0 = (x0 - 0.4f) * repeat;
    float u1 = (x1 - 0.4f) * repeat;
    float v0 = (z0 - 0.4f) * repeat + scroll;
    float v1 = (z1 - 0.4f) * repeat + scroll;
    const struct AxVertex points[] = {
        {x0,y,z0,u0,v0,light}, {x0,y,z1,u0,v1,light},
        {x1,y,z1,u1,v1,light}, {x1,y,z0,u1,v0,light}
    };
    ax_raster_quad(&frame, points, surface);
}

static void wall(float x0, float z0, float x1, float z1, float bottom, float top,
                 float light, const struct AxMaterial *surface)
{
    float u0 = (x0 + z0) * 20.0f;
    float u1 = (x1 + z1) * 20.0f;
    struct AxVertex points[] = {
        {x0,bottom,z0,u0,0.25f,light * 0.64f}, {x1,bottom,z1,u1,0.25f,light * 0.64f},
        {x1,top,z1,u1,0.0f,light}, {x0,top,z0,u0,0.0f,light}
    };
    ax_raster_quad(&frame, points, surface);
}

static float world(float cell)
{
    return 0.4f + cell * cell_width;
}

static void draw_mesh(enum Model id, struct Placement place, const struct AxMaterial *surface)
{
    const struct Mesh *mesh = &models[id];
    static struct AxVertex transformed[2048];
    static struct AxProjectedVertex projected[2048];
    float sine = sinf(place.angle);
    float cosine = cosf(place.angle);
    bool bonus = id >= BONUS0 && id <= BONUS5;
    bool tip_bonus = bonus && id != BONUS2;
    bool directional = bonus || (id >= BALL0 && id <= MINE);
    float half_x = 0, half_y = 0, half_z = 0;
    if (directional && !place.reflected) {
        float view_x = frame.x - place.x;
        float view_y = frame.y - place.y;
        float view_z = frame.z - place.z;
        float length = fmaxf(0.001f, sqrtf(view_x * view_x + view_y * view_y + view_z * view_z));
        half_x = view_x / length - 0.5f;
        half_y = view_y / length + 0.7071068f;
        half_z = view_z / length - 0.5f;
        length = fmaxf(0.001f, sqrtf(half_x * half_x + half_y * half_y + half_z * half_z));
        half_x /= length;
        half_y /= length;
        half_z /= length;
    }
    for (unsigned i = 0; i < mesh->count; ++i) {
        const uint8_t *bytes = mesh->vertices + i * MODEL_VERTEX_BYTES;
        float x = read_float(bytes);
        float y = read_float(bytes + 4);
        float z = read_float(bytes + 8);
        if (tip_bonus) {
            /* The ordinary pickups turn 90 degrees about X before their yaw. */
            float source_y = y;
            y = -z;
            z = source_y;
        }
        float width = (x * cosine - z * sine) * place.scale;
        float height = y * place.scale;
        float depth = (z * cosine + x * sine) * place.scale;
        if (id == GAME_OVER_BANNER) {
            /* The Windows banner spins about Z at 0x401240. */
            width = (x * cosine - y * sine) * place.scale;
            height = (y * cosine + x * sine) * place.scale;
            depth = z * place.scale;
        }
        height += place.y;
        if (place.reflected)
            height = -height;
        float light = read_float(bytes + 20);
        if (directional) {
            float nx = read_float(bytes + 24);
            float ny = read_float(bytes + (tip_bonus ? 32 : 28));
            float nz = read_float(bytes + (tip_bonus ? 28 : 32));
            if (tip_bonus)
                ny = -ny;
            /* Rotate source normals before applying the original playfield light. */
            float normal_x = nx * cosine - nz * sine;
            float normal_z = nz * cosine + nx * sine;
            light = 0.2f + fmaxf(0, -0.4f * normal_x + 0.5656854f * ny - 0.4f * normal_z);
            float highlight = fminf(1, fmaxf(0, normal_x * half_x + ny * half_y + normal_z * half_z));
            highlight *= highlight;
            highlight *= highlight;
            light += highlight * highlight * 0.32f;
        }
        transformed[i] = (struct AxVertex){place.x + width, height,
            place.z + depth, read_float(bytes + 12), read_float(bytes + 16),
            light};
        projected[i] = ax_raster_project(&frame, transformed[i]);
    }
    const uint8_t *face = mesh->faces;
    for (unsigned degree = ax_read_le32(face); degree; degree = ax_read_le32(face)) {
        face += 4;
        unsigned first = ax_read_le32(face) / 44;
        unsigned previous = ax_read_le32(face + 4) / 44;
        for (unsigned i = 2; i < degree; ++i) {
            unsigned next = ax_read_le32(face + i * 4) / 44;
            struct AxProjectedVertex a = projected[first], b = projected[previous], c = projected[next];
            if (a.inverse_z && b.inverse_z && c.inverse_z) {
                ax_raster_projected_triangle(&frame, a, b, c, surface);
            } else if (a.inverse_z || b.inverse_z || c.inverse_z) {
                const struct AxVertex points[] = {transformed[first], transformed[previous], transformed[next]};
                ax_raster_triangle(&frame, points, surface);
            }
            previous = next;
        }
        face += degree * 4;
    }
}

static void terrain(const struct AxGame *game, const struct Theme *theme, bool glass)
{
    struct AxMaterial raised = material(theme->raised, 0xffffffu, 255, true);
    struct AxMaterial empty = material(theme->open_field, 0xf0f6ffu, 189, false);
    struct AxMaterial edging = material(theme->raised, 0xffffffu, 255, true);
    bool covered[AX_FIELD_CELLS] = {0};
    for (int z = 0; z < AX_FIELD_SIZE; ++z) {
        for (int first = 0; first < AX_FIELD_SIZE;) {
            unsigned index = z * AX_FIELD_SIZE + first;
            bool is_raised = game->board.cells[index] == AX_FILLED;
            if (covered[index] || glass == is_raised) {
                ++first;
                continue;
            }
            float height = game->heights[index];
            int after = first + 1;
            while (after < AX_FIELD_SIZE &&
                   !covered[z * AX_FIELD_SIZE + after] &&
                   (game->board.cells[z * AX_FIELD_SIZE + after] == AX_FILLED) == is_raised &&
                   game->heights[z * AX_FIELD_SIZE + after] == height)
                ++after;
            int back = z + 1;
            while (back < AX_FIELD_SIZE) {
                int col = first;
                for (; col < after; ++col) {
                    unsigned next = back * AX_FIELD_SIZE + col;
                    if (covered[next] || (game->board.cells[next] == AX_FILLED) != is_raised ||
                        game->heights[next] != height)
                        break;
                }
                if (col != after)
                    break;
                for (col = first; col < after; ++col)
                    covered[back * AX_FIELD_SIZE + col] = true;
                ++back;
            }
            horizontal(world(first), world(z), world(after), world(back),
                       height, 20.0f, 0.0f, 0.7656854f, is_raised ? &raised : &empty);
            first = after;
        }
    }
    if (glass)
        return;
    for (int z = 0; z < AX_FIELD_SIZE; ++z) {
        for (int x = 0; x < AX_FIELD_SIZE; ++x) {
            unsigned offset = z * AX_FIELD_SIZE + x;
            if (game->board.cells[offset] != AX_FILLED)
                continue;
            float left = world(x);
            float right = world(x + 1);
            float front = world(z);
            float back = world(z + 1);
            float height = game->heights[offset];
            if (x != 0 && game->heights[offset - 1] < height)
                wall(left,front,left,back,game->heights[offset - 1],height,0.6f,&edging);
            if (x + 1 != AX_FIELD_SIZE && game->heights[offset + 1] < height)
                wall(right,front,right,back,game->heights[offset + 1],height,0.2f,&edging);
            if (z != 0 && game->heights[offset - AX_FIELD_SIZE] < height)
                wall(left,front,right,front,game->heights[offset - AX_FIELD_SIZE],height,0.6f,&edging);
            if (z + 1 != AX_FIELD_SIZE && game->heights[offset + AX_FIELD_SIZE] < height)
                wall(left,back,right,back,game->heights[offset + AX_FIELD_SIZE],height,0.2f,&edging);
        }
    }
    horizontal(0.3875f,0.3875f,0.4f,0.6125f,glass_height,20,0,0.84f,&edging);
    horizontal(0.6f,0.3875f,0.6125f,0.6125f,glass_height,20,0,0.84f,&edging);
    horizontal(0.4f,0.3875f,0.6f,0.4f,glass_height,20,0,0.84f,&edging);
    horizontal(0.4f,0.6f,0.6f,0.6125f,glass_height,20,0,0.84f,&edging);
    wall(0.3875f,0.3875f,0.6125f,0.3875f,-0.01f,glass_height,0.6f,&edging);
    wall(0.3875f,0.3875f,0.3875f,0.6125f,-0.01f,glass_height,0.6f,&edging);
    wall(0.6125f,0.3875f,0.6125f,0.6125f,-0.01f,glass_height,0.2f,&edging);
    wall(0.3875f,0.6125f,0.6125f,0.6125f,-0.01f,glass_height,0.2f,&edging);
}

static void shadow_at(float x, float z, float y, float source_y, float radius, unsigned opacity)
{
    struct AxMaterial shadow = {.color = 0x121825u, .opacity = opacity, .radial_mask = true};
    float lift = fmaxf(0, source_y - y);
    /* Project along the playfield light from 0x40ded0. */
    x += lift * 0.7071068f;
    z += lift * 0.7071068f;
    radius += lift * 0.08f;
    const struct AxVertex points[] = {
        {x-radius,y,z-radius,0,0,1},{x-radius,y,z+radius,0,1,1},
        {x+radius,y,z+radius,1,1,1},{x+radius,y,z-radius,1,0,1}
    };
    ax_raster_quad(&frame, points, &shadow);
}

static void actors(const struct AxGame *game, const struct AxCinematic *shot, float time, bool reflection)
{
    static const struct AxMaterial models[] = {
        {.texture = {game_atlas, 256, 256, false}, .color = 0xffffffu, .opacity = 255, .write_depth = true},
        {.texture = {game_atlas, 256, 256, false}, .color = 0xffffffu, .opacity = 110, .write_depth = true}
    };
    static const struct AxMaterial glow = {.texture = {game_atlas, 256, 256, false},
                                           .color = 0xfff0b0u, .opacity = 135, .additive = true};
    const struct AxMaterial *model = &models[reflection];
    for (unsigned i = 0; i < game->enemy_count; ++i) {
        const struct AxEnemy *enemy = &game->enemies[i];
        static const enum Model type[] = {BALL0, BALL2, MINE, PURSUER, DIGGER};
        enum Model id = type[enemy->type];
        if ((id == BALL0 || id == BALL2) && (i & 1u))
            ++id;
        float height = enemy->type == AX_MINE ? 0.013f + enemy->altitude : enemy->type == AX_PURSUER ?
            enemy->altitude : enemy->type == AX_DIGGER ? 0.005f : 0.0034f;
        float x = world(enemy->x);
        float z = world(enemy->y);
        if (!reflection)
            shadow_at(x,z,enemy->type == AX_MINE ? 0.0083f : 0.0004f,height,0.007f,185);
        draw_mesh(id, (struct Placement){x,height,z,time * (2.0f + i * 0.12f),1.0f,reflection}, model);
    }
    for (unsigned i = 0; i < AX_BONUSES; ++i) {
        struct AxBonusPose pose;
        if (ax_game_bonus_pose(game, i, &pose)) {
            if (!reflection)
                shadow_at(pose.x,pose.z,0.0004f,pose.y,0.0045f,150);
            draw_mesh((enum Model)(BONUS0 + i),
                (struct Placement){pose.x,pose.y,pose.z,pose.angle,pose.scale,reflection}, model);
        }
    }
    for (unsigned i = 0; i < game->trail_count; ++i) {
        unsigned index = game->trail[i];
        draw_mesh(game->burning[i] ? BURNED : TRAIL,
            (struct Placement){world(index % 64 + 0.5f),0,world(index / 64 + 0.5f),0,1,reflection}, model);
    }
    if (shot && shot->impacted && !reflection) {
        float fragment_x = shot->debris_x + sinf(shot->debris_angle) * 0.01f;
        float fragment_z = shot->debris_z + (cosf(shot->debris_angle) - 1.0f) * 0.01f;
        draw_mesh(ROTOR, (struct Placement){fragment_x,shot->debris_y,fragment_z,
                  shot->rotor_angle,1,false}, model);
    }
    if (shot && !shot->visible)
        return;
    float x = shot ? shot->x : game->craft_x;
    float z = shot ? shot->z : game->craft_z;
    float height = shot ? shot->y : game->craft_height;
    if (!reflection)
        shadow_at(x,z,game->cutting ? 0.0004f : 0.0083f,height + 0.006f,0.010f,200);
    draw_mesh(BODY, (struct Placement){x,height,z,0,1,reflection}, model);
    draw_mesh(ROTOR, (struct Placement){x,height,z,shot ? shot->rotor_angle : time * 48,1,reflection}, model);
    if (!reflection) {
        for (unsigned i = 0; i < 4; ++i) {
            float angle = (shot ? shot->spark_angle : time * 8) + i * 1.5707964f;
            float radius = shot ? shot->spark_radius : 0.004f;
            draw_mesh(GLOW, (struct Placement){x+cosf(angle)*radius,height+0.006f,
                      z+sinf(angle)*radius,0,1,false}, &glow);
        }
    }
}

static void particles(const struct AxParticle *points, unsigned count, uint32_t color, float size)
{
    struct AxMaterial surface = actor_material(game_atlas, color, 255, false, true);
    for (unsigned i = 0; i < count; ++i) {
        const struct AxParticle *p = points + i;
        if (p->y < 0)
            continue;
        ax_raster_billboard(&frame, (struct AxVertex){p->x,p->y,p->z,0.939453125f,0.126953125f,1},
                            size * AX_RENDER_WIDTH, 0.05859375f, &surface);
    }
}

static void flash(float x, float z, unsigned age, uint32_t color)
{
    float opacity = fminf(1, 1 - ((float)age - 75) * 0.004f);
    if (opacity <= 0)
        return;
    float size = 0.01f + age * 0.0002f;
    struct AxMaterial surface = actor_material(game_atlas, color, (unsigned)(255 * opacity), false, true);
    const struct AxVertex quad[] = {
        {x-size,0.1f,z+size,0.75390625f,0.62890625f,1},
        {x+size,0.1f,z+size,0.99609375f,0.62890625f,1},
        {x+size,0.1f,z-size,0.99609375f,0.87109375f,1},
        {x-size,0.1f,z-size,0.75390625f,0.87109375f,1}
    };
    ax_raster_quad(&frame, quad, &surface);
}

static void bonus_effects(const struct AxGame *game)
{
    static const uint32_t colors[] = {0xffff8f, 0x8f8fff, 0xff5f5f, 0xffffff, 0x8fff8f, 0xff8fff};
    for (unsigned kind = 0; kind < AX_BONUSES; ++kind) {
        const struct AxBonusBurst *burst = &game->bonus_bursts[kind];
        if (burst->age < 2500)
            particles(burst->particles, AX_BONUS_PARTICLES, colors[kind], 0.00053125f);
    }
}

static void animation_effects(const struct AxCinematic *shot)
{
    if (shot->kind != AX_CRASH)
        return;
    if (shot->age < 2500)
        particles(shot->trail, shot->trail_count, shot->trail_color, 0.000625f);
    if (shot->impacted) {
        static const uint32_t colors[] = {0x5fdf5f, 0xff7f7f, 0xdfdfdf};
        for (unsigned group = 0; group < 3; ++group)
            particles(shot->impact + group * 160, 160, colors[group], 0.00053125f);
        flash(shot->impact_x, shot->impact_z, shot->age - shot->impact_age, 0x00ffff);
    } else if (shot->strike_flash) {
        flash(shot->strike_x, shot->strike_z, shot->age, 0xff3200);
    }
}

static void animation_banner(const struct AxCinematic *shot)
{
    if (shot->kind == AX_ARRIVAL ||
        (shot->kind == AX_CRASH && (!shot->final_life || shot->age <= 3000)))
        return;
    float pitch = shot->kind == AX_CRASH ? 510.0f * 0.0030679616f : 1.5707964f;
    ax_raster_camera(&frame, 0, 0, 0, pitch, 0, gameplay_focal);
    static const struct AxMaterial surface = {.texture = {label_atlas, UI_ATLAS_SIZE, UI_ATLAS_SIZE, true},
                                              .color = 0xffffffu, .opacity = 255, .write_depth = true};
    if (shot->kind == AX_CRASH) {
        draw_mesh(GAME_OVER_BANNER,
                  (struct Placement){0,shot->banner_y,0.003f,shot->banner_rotation,1,false}, &surface);
    } else {
        float offset = 0;
        if (shot->kind == AX_CAMPAIGN_COMPLETE) {
            draw_mesh(GAME_BANNER, (struct Placement){0,shot->banner_y,0,0,1,false}, &surface);
            offset = -0.008f;
        }
        draw_mesh(COMPLETE_BANNER, (struct Placement){0,shot->banner_y,offset,0,1,false}, &surface);
    }
}

/* Camera, tint and selection offsets from the original in-game menu at 0x41c520. */
static void pause_menu(const struct AxPauseView *pause)
{
    float tint = pause->quitting ? (pause->y * 566.6666f + 156.0f) / 255.0f :
                                  (165.0f - pause->y * 300.0f) / 255.0f;
    float green = pause->quitting ? 1 + pause->y * (849.99994f / 255.0f) : 1;
    ax_raster_grade(&frame, tint, green, tint);
    ax_raster_camera(&frame, 0, 0, 0, 500.0f * 0.0030679616f, 0, gameplay_focal);
    static const float inactive_z[] = {0.0045f, 0, -0.0045f, -0.009f};
    static const float active_z[] = {0.0038f, 0, -0.0038f, -0.0076f};
    static const struct AxMaterial labels[] = {
        {.texture = {label_atlas, UI_ATLAS_SIZE, UI_ATLAS_SIZE, true}, .color = 0x969696u, .opacity = 255, .write_depth = true},
        {.texture = {label_atlas, UI_ATLAS_SIZE, UI_ATLAS_SIZE, true}, .color = 0xffffffu, .opacity = 255, .write_depth = true}
    };
    for (unsigned i = 0; i < 4; ++i) {
        bool selected = i == pause->selection;
        float y = pause->y + (selected ? 0.005f : 0);
        float z = selected ? active_z[i] : inactive_z[i];
        draw_mesh((enum Model)(PAUSE_QUIT + i), (struct Placement){0,y,z,0,1,false}, &labels[selected]);
    }
}

unsigned ax_scene_game(const struct AxGame *game, const struct AxCinematic *shot,
                       const struct AxPauseView *pause, unsigned elapsed, unsigned theme_index)
{
    const struct Theme *theme = &themes[theme_index];
    float time = elapsed * 0.001f;
    float camera_x = ((shot ? shot->x : game->craft_x) - 0.4f) * 0.5f + 0.45f;
    float camera_z = ((shot ? shot->z : game->craft_z) - 0.4f) * 0.5f + 0.35f;
    float pitch = 302.0f * 0.0030679616f;
    /* Normal play keeps the horizon fixed. Cinematics supply their own roll. */
    float roll = 0;
    if (shot) {
        camera_z += shot->camera_z_offset;
        roll = shot->roll;
        pitch = shot->pitch;
    }
    ax_raster_begin(&frame, camera_x, shot ? shot->camera_y : 0.103f,
                    camera_z, pitch, roll, gameplay_focal, 0x0d1828u);
    struct AxMaterial background = material(theme->sky, 0xffffffu, 255, true);
    horizontal(-0.2f,-0.2f,1.4f,1.4f,-0.04f,8.0f,time * 0.035f,0.72f,&background);
    float actor_time = pause ? pause->pose_time * 0.001f : time;
    actors(game, shot, actor_time, true);
    terrain(game, theme, true);
    terrain(game, theme, false);
    actors(game, shot, actor_time, false);
    if (shot) {
        ax_raster_grade(&frame, shot->light, shot->light * shot->color_fade,
                        shot->light * shot->color_fade);
        animation_effects(shot);
    }
    if (!pause && (!shot || shot->kind != AX_ARRIVAL))
        bonus_effects(game);
    if (shot)
        animation_banner(shot);
    if (pause)
        pause_menu(pause);
    return frame.triangles;
}

unsigned ax_scene_menu(unsigned selection, unsigned elapsed)
{
    float time = elapsed * 0.001f;
    ax_raster_begin(&frame, 0, 0.018f, -0.005f, 1.5707964f, 0, 230.0f, 0x0d162bu);
    struct AxMaterial backdrop = material(TAG('s','k','y','3'), 0xa2b4ddu, 255, true);
    backdrop.texture = ax_find_ui_texture(TAG('s','k','y','3'));
    horizontal(-0.15f,-0.15f,0.15f,0.15f,-0.017f,44.0f,time * 0.2f,0.9f,&backdrop);
    static const enum Model labels[] = {MENU_NEW, MENU_OPTIONS, MENU_SCORES, MENU_HELP, MENU_EXIT};
    static const struct AxMaterial buttons[] = {
        {.texture = {menu_atlas, UI_ATLAS_SIZE, UI_ATLAS_SIZE, true}, .color = 0xbfc0c6u, .opacity = 255, .write_depth = true},
        {.texture = {menu_atlas, UI_ATLAS_SIZE, UI_ATLAS_SIZE, true}, .color = 0xffffffu, .opacity = 255, .write_depth = true}
    };
    for (unsigned i = 0; i < sizeof(labels) / sizeof(*labels); ++i) {
        float z = 0.0015f - (float)i * 0.0044f;
        bool active = i == selection;
        draw_mesh(labels[i], (struct Placement){0,active ? 0.001f : 0,z,0,1.45f,false}, &buttons[active]);
    }
    ax_sprite(TAG('x','o','n','1'), 384, 44, 2, 0xffffffu);
    return frame.triangles;
}
