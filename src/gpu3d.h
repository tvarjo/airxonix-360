#ifndef AIRXONIX_GPU3D_H
#define AIRXONIX_GPU3D_H

#include "raster3d.h"

#include <xsdk/texture.h>

enum { AX_OUTPUT_WIDTH = 1920, AX_OUTPUT_HEIGHT = 1080 };

bool ax_gpu_initialize(unsigned width, unsigned height);
void ax_gpu_shutdown(void);
void ax_gpu_begin(uint32_t background);
void ax_gpu_triangle(struct AxProjectedVertex a, struct AxProjectedVertex b, struct AxProjectedVertex c,
                     const struct AxMaterial *material, bool foreground);
void ax_gpu_grade(float red, float green, float blue);
void ax_gpu_bitmap(struct AxTexture texture, int x, int y, int width, int height,
                   float u0, float v0, float u1, float v1, uint32_t tint, bool wrap);
bool ax_gpu_render(const XsdkTexture *output);

#endif
