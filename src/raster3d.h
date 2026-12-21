#ifndef AIRXONIX_RASTER3D_H
#define AIRXONIX_RASTER3D_H

#include <stdbool.h>
#include <stdint.h>

enum { AX_RENDER_WIDTH = 640, AX_RENDER_HEIGHT = 360 };

struct AxTexture {
    const uint8_t *pixels;
    unsigned width, height;
    bool argb;
};

struct AxVertex {
    float x, y, z, u, v, light;
};

struct AxProjectedVertex {
    float x, y, inverse_z, u, v, light;
};

struct AxMaterial {
    struct AxTexture texture;
    uint32_t color;
    unsigned opacity;
    bool write_depth;
    bool additive;
    bool radial_mask;
};

struct AxRaster {
    float x, y, z;
    float sine, cosine, roll_sine, roll_cosine;
    float focal;
    bool foreground;
    unsigned triangles;
};

void ax_raster_begin(struct AxRaster *raster, float x, float y, float z,
                     float pitch, float roll, float focal, uint32_t background);
void ax_raster_camera(struct AxRaster *raster, float x, float y, float z,
                     float pitch, float roll, float focal);
void ax_raster_grade(struct AxRaster *raster, float red, float green, float blue);
void ax_raster_triangle(struct AxRaster *raster, const struct AxVertex points[3],
                        const struct AxMaterial *material);
struct AxProjectedVertex ax_raster_project(const struct AxRaster *raster, struct AxVertex vertex);
void ax_raster_projected_triangle(struct AxRaster *raster, struct AxProjectedVertex a,
                                 struct AxProjectedVertex b, struct AxProjectedVertex c,
                                 const struct AxMaterial *material);
void ax_raster_quad(struct AxRaster *raster, const struct AxVertex points[4],
                    const struct AxMaterial *material);
void ax_raster_billboard(struct AxRaster *raster, struct AxVertex corner,
                        float size, float uv_span, const struct AxMaterial *material);

#endif
