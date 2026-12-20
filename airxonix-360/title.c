#include "presentation.h"
#include "audio.h"
#include "wire.h"
#ifndef AX_TITLE_DIAGNOSTIC
#include "frontend.h"
#include "gpu3d.h"
#endif

#include <xsdk/gpu.h>
#include <xsdk/kernel.h>
#include <xsdk/log.h>
#include <xsdk/present.h>
#include <xsdk/texture.h>
#include <xsdk/thread.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    SWAP_DWORDS = 64,
    CANVAS_WIDTH = AX_RENDER_WIDTH,
    CANVAS_HEIGHT = AX_RENDER_HEIGHT,
    BITMAP_LIMIT = 128,
    BITMAP_HEADER_BYTES = 16
};

#ifdef AX_TITLE_DIAGNOSTIC
extern const uint8_t airxonix_title_begin[];
extern const uint8_t airxonix_title_end[];
extern const uint8_t airxonix_bitmaps_begin[];
extern const uint8_t airxonix_bitmaps_end[];
#endif

struct Bitmap {
    uint32_t tag;
    const uint8_t *pixels;
    uint32_t width;
    uint32_t height;
};

static struct Bitmap bitmaps[BITMAP_LIMIT];
static unsigned bitmap_count;
#ifdef AX_TITLE_DIAGNOSTIC
static uint32_t canvas[CANVAS_WIDTH * CANVAS_HEIGHT];
static XsdkTexture texture;
#else
static uint8_t bitmap_pack[548000];
static uint8_t ui_pack[6111456];
static struct Bitmap ui_bitmaps[BITMAP_LIMIT];
static unsigned ui_count;
static XsdkTexture output;
static bool console_display;
#endif
static bool wait_for_present(void);

#ifndef AX_TITLE_DIAGNOSTIC
static bool read_art_pack(const char *path, uint8_t *buffer, size_t size)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        xsdk_log_write("AirXonix: missing %s. Run extract_assets.py before copying the game.", path);
        return false;
    }
    bool ok = fread(buffer, 1, size, file) == size && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    if (!ok)
        xsdk_log_write("AirXonix: unexpected size or read error in %s", path);
    return ok;
}
#endif

/* program.exe 0x4099c0 indexes records by their stored little-endian lengths. */
static bool index_bitmaps(const uint8_t *record, const uint8_t *end, unsigned bytes_per_pixel,
                          struct Bitmap entries[BITMAP_LIMIT], unsigned *count)
{
    size_t remaining = (uintptr_t)end - (uintptr_t)record;
    for (*count = 0; *count < BITMAP_LIMIT; ++*count) {
        if (remaining < sizeof(uint32_t))
            return false;
        uint32_t length = ax_read_le32(record);
        if (length == 0)
            return true;
        if (length < BITMAP_HEADER_BYTES || length > remaining)
            return false;
        uint32_t width = ax_read_le32(record + 8);
        uint32_t height = ax_read_le32(record + 12);
        if (width == 0 || height == 0 || height > (length - BITMAP_HEADER_BYTES) / bytes_per_pixel / width)
            return false;
        entries[*count] = (struct Bitmap){
            .tag = ax_read_le32(record + 4),
            .pixels = record + BITMAP_HEADER_BYTES,
            .width = width,
            .height = height
        };
        record += length;
        remaining -= length;
    }
    return true;
}

bool ax_draw_title(void)
{
#ifndef AX_TITLE_DIAGNOSTIC
    ax_gpu_begin(0);
    struct AxTexture title = ax_find_ui_texture(AX_TAG('t','i','t','l'));
    if (!title.pixels)
        return false;
    unsigned width = title.width / AX_UI_SCALE, height = title.height / AX_UI_SCALE;
    if (!width || !height)
        return false;
    unsigned sx = AX_WIDTH / width, sy = AX_HEIGHT / height;
    unsigned scale = sx < sy ? sx : sy;
    ax_gpu_bitmap(title, (AX_WIDTH - width * scale) / 2, (AX_HEIGHT - height * scale) / 2,
                  width * scale, height * scale, 0, 0, 1, 1, 0xffffffu, false);
    return true;
#else
    static bool logged;
    const uint8_t *dib = airxonix_title_begin;
    size_t size = (uintptr_t)airxonix_title_end - (uintptr_t)dib;
    if (size < 40 || ax_read_le32(dib) != 40 || ax_read_le32(dib + 12) != 0x00180001 ||
        ax_read_le32(dib + 16) != 0)
        return false;

    uint32_t width = ax_read_le32(dib + 4);
    uint32_t height = ax_read_le32(dib + 8);
    if (!width || !height || width > AX_WIDTH || height > AX_HEIGHT)
        return false;

    uint32_t stride = (width * 3u + 3u) & ~3u;
    if (height * stride > size - 40)
        return false;

    uint32_t scale_x = AX_WIDTH / width;
    uint32_t scale_y = AX_HEIGHT / height;
    uint32_t scale = scale_x < scale_y ? scale_x : scale_y;
    uint32_t display_width = width * scale / 2;
    uint32_t display_height = height * scale / 2;
    uint32_t left = (CANVAS_WIDTH - display_width) / 2;
    uint32_t top = (CANVAS_HEIGHT - display_height) / 2;
    for (size_t i = 0; i < CANVAS_WIDTH * CANVAS_HEIGHT; ++i)
        canvas[i] = 0xff000000u;

    for (uint32_t y = 0; y < display_height; ++y) {
        const uint8_t *source = dib + 40 + (height - 1 - (y * 2) / scale) * stride;
        uint32_t *target = canvas + (top + y) * CANVAS_WIDTH + left;
        for (uint32_t x = 0; x < display_width; ++x) {
            const uint8_t *bgr = source + ((x * 2) / scale) * 3;
            target[x] = 0xff000000u | ((uint32_t)bgr[2] << 16) | ((uint32_t)bgr[1] << 8) | bgr[0];
        }
    }

    if (!logged) {
        xsdk_log_write("AirXonix: decoded original title bitmap (%ux%u)", width, height);
        logged = true;
    }
    return true;
#endif
}

static const struct Bitmap *find_bitmap(const struct Bitmap *entries, unsigned count, uint32_t tag)
{
    for (unsigned index = 0; index < count; ++index)
        if (entries[index].tag == tag)
            return &entries[index];
    return NULL;
}

struct AxTexture ax_find_texture(uint32_t tag)
{
    const struct Bitmap *bitmap = find_bitmap(bitmaps, bitmap_count, tag);
    if (!bitmap)
        return (struct AxTexture){0};
    return (struct AxTexture){bitmap->pixels, bitmap->width, bitmap->height, false};
}

#ifndef AX_TITLE_DIAGNOSTIC
struct AxTexture ax_find_ui_texture(uint32_t tag)
{
    const struct Bitmap *bitmap = find_bitmap(ui_bitmaps, ui_count, tag);
    if (!bitmap)
        return (struct AxTexture){0};
    return (struct AxTexture){bitmap->pixels, bitmap->width, bitmap->height, true};
}
#endif
bool ax_capture_frame(const char *path)
{
#ifdef AX_TITLE_DIAGNOSTIC
    enum { CAPTURE_WIDTH = CANVAS_WIDTH, CAPTURE_HEIGHT = CANVAS_HEIGHT };
    const uint32_t *pixels = canvas;
#else
    const unsigned CAPTURE_WIDTH = output.width, CAPTURE_HEIGHT = output.height;
    if (!wait_for_present())
        return false;
    uint32_t *pixels = malloc(CAPTURE_WIDTH * CAPTURE_HEIGHT * sizeof(*pixels));
    if (!pixels)
        return false;
    xsdk_texture_download_rows(&output, 0, 0, CAPTURE_HEIGHT, pixels, CAPTURE_WIDTH * sizeof(*pixels));
#endif
    FILE *file = fopen(path, "wb");
    if (!file) {
#ifndef AX_TITLE_DIAGNOSTIC
        free(pixels);
#endif
        return false;
    }
    enum { HEADER = 54 };
    const unsigned row_bytes = (CAPTURE_WIDTH * 3u + 3u) & ~3u;
    uint8_t header[HEADER] = {'B', 'M'};
    ax_write_le32(header + 2, HEADER + row_bytes * CAPTURE_HEIGHT);
    ax_write_le32(header + 10, HEADER);
    ax_write_le32(header + 14, 40);
    ax_write_le32(header + 18, CAPTURE_WIDTH);
    ax_write_le32(header + 22, CAPTURE_HEIGHT);
    header[26] = 1;
    header[28] = 24;
    ax_write_le32(header + 34, row_bytes * CAPTURE_HEIGHT);
    bool ok = fwrite(header, 1, HEADER, file) == HEADER;
    for (unsigned y = CAPTURE_HEIGHT; y-- > 0 && ok;) {
        uint8_t row[row_bytes];
        memset(row + CAPTURE_WIDTH * 3u, 0, row_bytes - CAPTURE_WIDTH * 3u);
        for (unsigned x = 0; x < CAPTURE_WIDTH; ++x) {
            uint32_t pixel = pixels[y * CAPTURE_WIDTH + x];
#ifndef AX_TITLE_DIAGNOSTIC
            if (console_display)
                pixel >>= 8;
#endif
            row[x * 3] = (uint8_t)pixel;
            row[x * 3 + 1] = (uint8_t)(pixel >> 8);
            row[x * 3 + 2] = (uint8_t)(pixel >> 16);
        }
        ok = fwrite(row, 1, sizeof(row), file) == sizeof(row);
    }
    if (fclose(file) != 0)
        ok = false;
#ifndef AX_TITLE_DIAGNOSTIC
    free(pixels);
#endif
    return ok;
}

#ifndef AX_TITLE_DIAGNOSTIC
void ax_rect(int x, int y, int width, int height, uint32_t color)
{
    ax_gpu_bitmap((struct AxTexture){0}, x, y, width, height, 0, 0, 1, 1, color, false);
}

static void draw_region(struct AxTexture bitmap, int x, int y, int scale,
                        unsigned sx, unsigned sy, unsigned width, unsigned height, uint32_t tint)
{
    if (!bitmap.pixels)
        return;
    float u = (float)AX_UI_SCALE / bitmap.width, v = (float)AX_UI_SCALE / bitmap.height;
    ax_gpu_bitmap(bitmap, x, y, width * scale, height * scale,
                  sx * u, sy * v, (sx + width) * u, (sy + height) * v, tint, false);
}

void ax_sprite(uint32_t tag, int x, int y, int scale, uint32_t tint)
{
    struct AxTexture bitmap = ax_find_ui_texture(tag);
    draw_region(bitmap, x, y, scale, 0, 0, bitmap.width / AX_UI_SCALE, bitmap.height / AX_UI_SCALE, tint);
}

void ax_digits(unsigned value, unsigned width, int x, int y)
{
    struct AxTexture digits = ax_find_ui_texture(AX_TAG('c', 'n', 't', '2'));
    while (width > 0) {
        --width;
        unsigned digit = value % 10;
        draw_region(digits, x + (int)width * 32, y, 2, (digit + 1) * 16, 0, 16, 22, 0xffffffu);
        value /= 10;
    }
}

void ax_text(const char *text, int x, int y, int scale, uint32_t tint)
{
    struct AxTexture font = ax_find_ui_texture(AX_TAG('f', 'o', 'n', 't'));
    for (; *text; ++text, x += 16 * scale) {
        unsigned code = (unsigned char)*text;
        if (code < 32 || code > 127)
            code = '?';
        unsigned glyph = code - 32;
        draw_region(font, x, y, scale, (glyph % 16) * 16, (glyph / 16) * 16, 16, 16, tint);
    }
}

void ax_tile_background(uint32_t tag, int scroll)
{
    ax_gpu_begin(0x122334u);
    struct AxTexture bitmap = ax_find_ui_texture(tag);
    if (bitmap.pixels) {
        float offset = (scroll & 63) / 64.0f;
        ax_gpu_bitmap(bitmap, 0, 0, AX_WIDTH, AX_HEIGHT, 0, offset,
                      AX_WIDTH / 256.0f, offset + AX_HEIGHT / 256.0f, 0x606a76u, true);
    }
}
#endif

static uint32_t present_fence;
static bool present_pending;

static bool wait_for_present(void)
{
    if (!present_pending)
        return true;
    if (xsdk_gpu_wait(present_fence, 1000) != STATUS_SUCCESS)
        return false;
    present_pending = false;
    return true;
}

static void submit_frame(XsdkTexture *texture)
{
    uint32_t fetch[XSDK_TEXTURE_FETCH_DWORDS];
    memcpy(fetch, texture->fetch, sizeof fetch);
    uint32_t address = (uint32_t)(uintptr_t)texture->texels;
    fetch[1] = (fetch[1] & 0xfffu) | address;

    uint32_t system[SWAP_DWORDS] = {0};
    uint32_t system_value = 0;
    uint32_t format = 6;
    uint32_t color_space = 0;
    uint32_t width = texture->width;
    uint32_t height = texture->height;
    static volatile uint32_t writeback;
    VdGetSystemCommandBuffer(system, &system_value);
    volatile uint32_t *commands = xsdk_gpu_reserve(SWAP_DWORDS);
    VdSwap(commands, fetch, &writeback, system, system_value,
           &address, &format, &color_space, &width, &height);
    present_fence = xsdk_gpu_fence();
    present_pending = true;
}

bool ax_present(void)
{
    if (!wait_for_present())
        return false;
#ifdef AX_TITLE_DIAGNOSTIC
    xsdk_texture_upload(&texture, 0, canvas, CANVAS_WIDTH * sizeof(canvas[0]));
    submit_frame(&texture);
#else
    if (console_display) {
        uint32_t address;
        if (xsdk_present_begin(&address, 1000) != STATUS_SUCCESS) {
            xsdk_log_write("AirXonix: timed out waiting for the console display");
            return false;
        }
        xsdk_texture_attach(&output, xsdk_present_pixels(address));
    }
    if (!ax_gpu_render(&output)) {
        xsdk_log_write("AirXonix: native frame submission failed");
        return false;
    }
    if (console_display) {
        xsdk_present_end();
        present_fence = xsdk_gpu_fence();
        present_pending = true;
    } else {
        submit_frame(&output);
    }
#endif
    return true;
}

int main(void)
{
    xsdk_log_set_dbgprint(true);
#ifdef AX_TITLE_DIAGNOSTIC
    const uint8_t *bitmap_start = airxonix_bitmaps_begin;
    const uint8_t *bitmap_end = airxonix_bitmaps_end;
#else
    if (!read_art_pack("game:\\assets\\art\\bitmaps.bin", bitmap_pack, sizeof(bitmap_pack)) ||
        !read_art_pack("game:\\assets\\art\\ui.argb", ui_pack, sizeof(ui_pack)))
        return 1;
    const uint8_t *bitmap_start = bitmap_pack;
    const uint8_t *bitmap_end = bitmap_pack + sizeof(bitmap_pack);
    if (!index_bitmaps(ui_pack, ui_pack + sizeof(ui_pack), 4, ui_bitmaps, &ui_count) || !ui_count) {
        xsdk_log_write("AirXonix: invalid UI bitmap pack");
        return 1;
    }
#endif
    if (!index_bitmaps(bitmap_start, bitmap_end, 2, bitmaps, &bitmap_count) || bitmap_count == 0) {
        xsdk_log_write("AirXonix: invalid original bitmap pack");
        return 1;
    }
    xsdk_log_write("AirXonix: indexed %u original bitmaps, first tag %08X (%ux%u)",
                   bitmap_count, (unsigned)bitmaps[0].tag,
                   (unsigned)bitmaps[0].width, (unsigned)bitmaps[0].height);
    if (!NT_SUCCESS(xsdk_gpu_open())) {
        xsdk_log_write("AirXonix: GPU initialization failed");
        return 1;
    }

#ifdef AX_TITLE_DIAGNOSTIC
    NTSTATUS status = xsdk_texture_create(&texture, XSDK_FORMAT_A8R8G8B8,
                                         CANVAS_WIDTH, CANVAS_HEIGHT, 1, false);
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("AirXonix: title buffer allocation failed: %08X", (unsigned)status);
        xsdk_gpu_close();
        return 1;
    }

    bool presented = ax_draw_title() && ax_present() && wait_for_present();
    xsdk_log_write(presented ? "AirXonix: original title frame submitted" :
                               "AirXonix: title frame submission failed");
    while (presented) {
        INPUT_STATE input = {0};
        if (XamInputGetState(0, 0, &input) == ERROR_SUCCESS &&
            (input.gamepad.buttons & INPUT_GAMEPAD_BACK))
            break;
        xsdk_thread_sleep(16);
        submit_frame(&texture);
        if (!wait_for_present()) {
            presented = false;
            xsdk_log_write("AirXonix: title frame submission failed after startup");
        }
    }
    int result = presented ? 0 : 1;
#else
    uint32_t width = AX_OUTPUT_WIDTH, height = AX_OUTPUT_HEIGHT;
    NTSTATUS status = xsdk_present_open(XSDK_DISPLAY_720P, 3, 1, &width, &height);
    if (status == STATUS_SUCCESS) {
        console_display = true;
        status = xsdk_texture_init(&output, XSDK_FORMAT_B8G8R8A8, width, height, 1, true);
    } else if (status == STATUS_NOT_SUPPORTED || status == STATUS_IO_TIMEOUT) {
        /* Xenia can report a viewport but leave the display controller's LUT autofill unimplemented. */
        xsdk_log_write("AirXonix: using emulator presentation (display status %08X)", (unsigned)status);
        width = AX_OUTPUT_WIDTH;
        height = AX_OUTPUT_HEIGHT;
        status = xsdk_texture_create(&output, XSDK_FORMAT_A8R8G8B8, width, height, 1, true);
    }
    if (status != STATUS_SUCCESS || !ax_gpu_initialize(width, height)) {
        xsdk_log_write("AirXonix: renderer initialization failed (display status %08X)", (unsigned)status);
        ax_gpu_shutdown();
        if (console_display)
            xsdk_present_close();
        else if (output.texels)
            xsdk_texture_free(&output);
        xsdk_gpu_close();
        return 1;
    }
    xsdk_log_write("AirXonix: loaded %u upscaled menu and HUD bitmaps", ui_count);
    int result = ax_run_frontend();
#endif
    if (!wait_for_present())
        result = 1;
#ifndef AX_TITLE_DIAGNOSTIC
    if (console_display)
        xsdk_present_close();
#endif
    if (NT_SUCCESS(xsdk_gpu_close())) {
#ifndef AX_TITLE_DIAGNOSTIC
        ax_gpu_shutdown();
        if (!console_display)
            xsdk_texture_free(&output);
#else
        xsdk_texture_free(&texture);
#endif
    }
    return result;
}
