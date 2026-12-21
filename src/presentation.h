#ifndef AIRXONIX_PRESENTATION_H
#define AIRXONIX_PRESENTATION_H

#include "raster3d.h"

#include <stdbool.h>
#include <stdint.h>

enum { AX_WIDTH = 1280, AX_HEIGHT = 720, AX_UI_SCALE = 3 };

bool ax_draw_title(void);
void ax_rect(int x, int y, int width, int height, uint32_t color);
struct AxTexture ax_find_texture(uint32_t tag);
struct AxTexture ax_find_ui_texture(uint32_t tag);
bool ax_capture_frame(const char *path);
void ax_sprite(uint32_t tag, int x, int y, int scale, uint32_t tint);
void ax_digits(unsigned value, unsigned width, int x, int y);
void ax_text(const char *text, int x, int y, int scale, uint32_t tint);
void ax_tile_background(uint32_t tag, int scroll);
bool ax_present(void);

#endif
