#include "levels.h"
#include "wire.h"

#include <string.h>

enum {
    MAX_MODES = 8,
    MODE_NAME_BYTES = 12,
    LEVEL_COUNTS = 4 + MAX_MODES * MODE_NAME_BYTES,
    LEVEL_OFFSETS = LEVEL_COUNTS + MAX_MODES * 4,
    LEVEL_RECORDS = LEVEL_OFFSETS + MAX_MODES * 4,
    LEVEL_RECORD_BYTES = 28,
    MAX_RECORDS = (AX_LEVELS_BYTES - LEVEL_RECORDS) / LEVEL_RECORD_BYTES
};

bool ax_catalog_open(struct AxLevelCatalog *catalog, const uint8_t *bytes, size_t length)
{
    if (length != AX_LEVELS_BYTES)
        return false;
    unsigned count = ax_read_le32(bytes);
    if (count == 0 || count > MAX_MODES)
        return false;
    for (unsigned mode = 0; mode < count; ++mode) {
        unsigned start = ax_read_le32(bytes + LEVEL_OFFSETS + mode * 4);
        unsigned levels = ax_read_le32(bytes + LEVEL_COUNTS + mode * 4);
        if (start >= MAX_RECORDS || levels == 0 || levels > MAX_RECORDS - start ||
            !memchr(bytes + 4 + mode * MODE_NAME_BYTES, '\0', MODE_NAME_BYTES))
            return false;
    }

    *catalog = (struct AxLevelCatalog){bytes, count};
    return true;
}

const char *ax_mode_name(const struct AxLevelCatalog *catalog, unsigned mode)
{
    return mode < catalog->mode_count ? (const char *)catalog->bytes + 4 + mode * MODE_NAME_BYTES : NULL;
}

unsigned ax_level_count(const struct AxLevelCatalog *catalog, unsigned mode)
{
    return mode < catalog->mode_count ? ax_read_le32(catalog->bytes + LEVEL_COUNTS + mode * 4) : 0;
}

bool ax_level_read(const struct AxLevelCatalog *catalog, unsigned mode, unsigned index,
                   struct AxLevel *level)
{
    if (index >= ax_level_count(catalog, mode))
        return false;

    unsigned first = ax_read_le32(catalog->bytes + LEVEL_OFFSETS + mode * 4);
    const uint8_t *record = catalog->bytes + LEVEL_RECORDS + (first + index) * LEVEL_RECORD_BYTES;
    *level = (struct AxLevel){ .ball_speed = record[0], .ball_count = record[1],
        .heavy_ball_count = record[2], .mine_speed = record[3], .mine_count = record[4],
        .pursuer_speed = record[5], .digger_speed = record[6], .flags = record[7] };
    memcpy(level->shape, record + 8, AX_LEVEL_SHAPES);
    memcpy(level->center_x, record + 13, AX_LEVEL_SHAPES);
    memcpy(level->center_y, record + 18, AX_LEVEL_SHAPES);
    memcpy(level->size, record + 23, AX_LEVEL_SHAPES);
    return true;
}

/* Original level board and capture requirement at program.exe 0x4171a0. */
bool ax_board_init(struct AxBoard *board, const struct AxLevel *level)
{
    memset(board, 0, sizeof(*board));
    for (unsigned y = 0; y < AX_FIELD_SIZE; ++y) {
        for (unsigned x = 0; x < AX_FIELD_SIZE; ++x) {
            bool filled = x == 0 || y == 0 || x == AX_FIELD_SIZE - 1 || y == AX_FIELD_SIZE - 1;
            for (unsigned shape = 0; shape < AX_LEVEL_SHAPES && !filled; ++shape) {
                int dx = (int)x - level->center_x[shape];
                int dy = (int)y - level->center_y[shape];
                int size = level->size[shape];
                if (level->shape[shape] == 1)
                    filled = dx >= -size && dx < size && dy >= -size && dy < size;
                else if (level->shape[shape] == 2)
                    filled = dx * dx + dy * dy < size * size;
            }
            if (filled) {
                board->cells[y * AX_FIELD_SIZE + x] = AX_FILLED;
                ++board->initially_filled;
            }
        }
    }

    unsigned unavailable = board->initially_filled + level->ball_count * 100u +
        level->heavy_ball_count * 120u + (level->digger_speed != 0 ? 100u : 0u);
    if (unavailable >= AX_FIELD_CELLS)
        return false;
    board->capture_target = AX_FIELD_CELLS - unavailable;
    return true;
}
