#ifndef AIRXONIX_LEVELS_H
#define AIRXONIX_LEVELS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    AX_FIELD_SIZE = 64,
    AX_FIELD_CELLS = AX_FIELD_SIZE * AX_FIELD_SIZE,
    AX_LEVEL_SHAPES = 5,
    AX_LEVELS_BYTES = 7332
};

enum AxCell {
    AX_OPEN = 0,
    AX_FILLED = 0x20,
    AX_TRAIL = 0x40
};

struct AxLevelCatalog {
    const uint8_t *bytes;
    uint32_t mode_count;
};

struct AxLevel {
    uint8_t ball_speed;
    uint8_t ball_count;
    uint8_t heavy_ball_count;
    uint8_t mine_speed;
    uint8_t mine_count;
    uint8_t pursuer_speed;
    uint8_t digger_speed;
    uint8_t flags;
    uint8_t shape[AX_LEVEL_SHAPES];
    uint8_t center_x[AX_LEVEL_SHAPES];
    uint8_t center_y[AX_LEVEL_SHAPES];
    uint8_t size[AX_LEVEL_SHAPES];
};

struct AxBoard {
    uint8_t cells[AX_FIELD_CELLS];
    unsigned initially_filled;
    unsigned capture_target;
};

bool ax_catalog_open(struct AxLevelCatalog *catalog, const uint8_t *bytes, size_t length);
const char *ax_mode_name(const struct AxLevelCatalog *catalog, unsigned mode);
unsigned ax_level_count(const struct AxLevelCatalog *catalog, unsigned mode);
bool ax_level_read(const struct AxLevelCatalog *catalog, unsigned mode, unsigned index,
                   struct AxLevel *level);
bool ax_board_init(struct AxBoard *board, const struct AxLevel *level);

#endif
