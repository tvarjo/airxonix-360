#include "raster3d.h"
#include "gpu3d.h"

#include <math.h>
#include <stddef.h>

static const float near_plane = 0.008f;

void ax_raster_camera(struct AxRaster *raster, float x, float y, float z,
                      float pitch, float roll, float focal)
{
    raster->x = x;
    raster->y = y;
    raster->z = z;
    raster->sine = sinf(pitch);
    raster->cosine = cosf(pitch);
    raster->roll_sine = sinf(roll);
    raster->roll_cosine = cosf(roll);
    raster->focal = focal;
    raster->foreground = true;
}

void ax_raster_begin(struct AxRaster *raster, float x, float y, float z,
                     float pitch, float roll, float focal, uint32_t background)
{
    ax_raster_camera(raster, x, y, z, pitch, roll, focal);
    raster->triangles = 0;
    raster->foreground = false;
    ax_gpu_begin(background);
}

void ax_raster_grade(struct AxRaster *raster, float red, float green, float blue)
{
    (void)raster;
    ax_gpu_grade(red, green, blue);
}

static struct AxVertex camera_space(const struct AxRaster *raster, struct AxVertex v)
{
    float x = v.x - raster->x;
    float y = v.y - raster->y;
    float z = v.z - raster->z;
    float down = -y * raster->cosine - z * raster->sine;
    v.x = x * raster->roll_cosine - down * raster->roll_sine;
    v.y = x * raster->roll_sine + down * raster->roll_cosine;
    v.z = z * raster->cosine - y * raster->sine;
    return v;
}

static struct AxVertex intersect(struct AxVertex a, struct AxVertex b)
{
    float t = (near_plane - a.z) / (b.z - a.z);
    return (struct AxVertex){
        a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, near_plane,
        a.u + (b.u - a.u) * t, a.v + (b.v - a.v) * t,
        a.light + (b.light - a.light) * t
    };
}

static struct AxProjectedVertex project(const struct AxRaster *raster, struct AxVertex v)
{
    float d = 1.0f / v.z;
    return (struct AxProjectedVertex){
        AX_RENDER_WIDTH * 0.5f + v.x * raster->focal * d,
        AX_RENDER_HEIGHT * 0.5f + v.y * raster->focal * d,
        d, v.u * d, v.v * d, v.light * d
    };
}

static void rasterize(struct AxRaster *raster, struct AxProjectedVertex a, struct AxProjectedVertex b,
                      struct AxProjectedVertex c, const struct AxMaterial *material)
{
    ax_gpu_triangle(a, b, c, material, raster->foreground);
    ++raster->triangles;
}
static void polygon(struct AxRaster *raster, const struct AxVertex *vertices, unsigned count,
                    const struct AxMaterial *material)
{
    struct AxVertex clipped[5];
    unsigned size = 0;
    struct AxVertex prev = camera_space(raster, vertices[count - 1]);
    for (unsigned i = 0; i < count; ++i) {
        struct AxVertex v = camera_space(raster, vertices[i]);
        if ((prev.z >= near_plane) != (v.z >= near_plane))
            clipped[size++] = intersect(prev, v);
        if (v.z >= near_plane)
            clipped[size++] = v;
        prev = v;
    }
    if (size < 3)
        return;
    struct AxProjectedVertex first = project(raster, clipped[0]);
    struct AxProjectedVertex last = project(raster, clipped[1]);
    for (unsigned i = 2; i < size; ++i) {
        struct AxProjectedVertex next = project(raster, clipped[i]);
        rasterize(raster, first, last, next, material);
        last = next;
    }
}

void ax_raster_triangle(struct AxRaster *raster, const struct AxVertex points[3],
                        const struct AxMaterial *material)
{
    polygon(raster, points, 3, material);
}

struct AxProjectedVertex ax_raster_project(const struct AxRaster *raster, struct AxVertex vertex)
{
    struct AxVertex view = camera_space(raster, vertex);
    return view.z >= near_plane ? project(raster, view) : (struct AxProjectedVertex){0};
}

void ax_raster_projected_triangle(struct AxRaster *raster, struct AxProjectedVertex a,
                                 struct AxProjectedVertex b, struct AxProjectedVertex c,
                                 const struct AxMaterial *material)
{
    rasterize(raster, a, b, c, material);
}

void ax_raster_quad(struct AxRaster *raster, const struct AxVertex points[4],
                    const struct AxMaterial *material)
{
    polygon(raster, points, 4, material);
}

void ax_raster_billboard(struct AxRaster *raster, struct AxVertex corner,
                        float size, float uv_span, const struct AxMaterial *material)
{
    corner = camera_space(raster, corner);
    if (corner.z < near_plane)
        return;
    struct AxProjectedVertex a = project(raster, corner);
    float d = size * a.inverse_z;
    float uv = uv_span * a.inverse_z;
    struct AxProjectedVertex b = {a.x+d, a.y, a.inverse_z, a.u+uv, a.v, a.light};
    struct AxProjectedVertex c = {a.x+d, a.y+d, a.inverse_z, a.u+uv, a.v+uv, a.light};
    struct AxProjectedVertex e = {a.x, a.y+d, a.inverse_z, a.u, a.v+uv, a.light};
    rasterize(raster, a, b, c, material);
    rasterize(raster, a, c, e, material);
}
