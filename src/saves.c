#include "saves.h"
#include "wire.h"

#include <math.h>
#include <string.h>

enum { SELECTED_MODE = 12, VOICE = 36, FIRST_SLOT = 40, SLOT_BYTES = 24, SELECTED_SLOT = 280 };

/* Settings and nine slots stored by program.exe 0x420f20 and 0x4109b0. */
void ax_saves_defaults(struct AxSaves *saves)
{
    static const uint32_t settings[] = {
        0x44480000, 0x447a0000, 0x44480000, 0, 0, 'A', 'Z', 'X', 'C', 1
    };
    memset(saves, 0, sizeof(*saves));
    for (size_t i = 0; i < sizeof(settings) / sizeof(*settings); ++i)
        ax_write_le32(saves->bytes + i * 4, settings[i]);
}

static float setting(const uint8_t bytes[4], float fallback)
{
    uint32_t bits = ax_read_le32(bytes);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return isfinite(value) && value >= 0.0f && value <= 1000.0f ? value : fallback;
}

static void store_setting(uint8_t bytes[4], float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    ax_write_le32(bytes, bits);
}

struct AxPreferences ax_read_preferences(const struct AxSaves *saves)
{
    return (struct AxPreferences){setting(saves->bytes, 800.0f), setting(saves->bytes + 4, 1000.0f),
        setting(saves->bytes + 8, 800.0f), ax_read_le32(saves->bytes + VOICE) != 0};
}

void ax_store_preferences(struct AxSaves *saves, const struct AxPreferences *preferences)
{
    store_setting(saves->bytes, preferences->difficulty);
    store_setting(saves->bytes + 4, preferences->effects);
    store_setting(saves->bytes + 8, preferences->music);
    ax_write_le32(saves->bytes + VOICE, preferences->voice);
}

static bool checkpoint_valid(const struct AxLevelCatalog *catalog, const struct AxCheckpoint *checkpoint)
{
    return checkpoint->level > 0 && checkpoint->level <= ax_level_count(catalog, checkpoint->mode) &&
           checkpoint->lives > 0 && checkpoint->score <= INT32_MAX && checkpoint->restarts <= 5;
}

bool ax_save_get(const struct AxSaves *saves, const struct AxLevelCatalog *catalog,
                 unsigned slot, struct AxCheckpoint *checkpoint)
{
    if (slot >= AX_SAVE_SLOTS)
        return false;
    const uint8_t *record = saves->bytes + FIRST_SLOT + slot * SLOT_BYTES;
    if (ax_read_le32(record) == 0)
        return false;
    struct AxCheckpoint result = {
        ax_read_le32(record + 4), ax_read_le32(record + 8), ax_read_le32(record + 12),
        ax_read_le32(record + 16), ax_read_le32(record + 20)
    };
    if (!checkpoint_valid(catalog, &result))
        return false;
    *checkpoint = result;
    return true;
}

bool ax_save_set(struct AxSaves *saves, const struct AxLevelCatalog *catalog,
                 unsigned slot, const struct AxCheckpoint *checkpoint)
{
    if (slot >= AX_SAVE_SLOTS || !checkpoint_valid(catalog, checkpoint))
        return false;
    uint8_t *record = saves->bytes + FIRST_SLOT + slot * SLOT_BYTES;
    ax_write_le32(record, 1);
    ax_write_le32(record + 4, checkpoint->mode);
    ax_write_le32(record + 8, checkpoint->level);
    ax_write_le32(record + 12, checkpoint->score);
    ax_write_le32(record + 16, checkpoint->lives);
    ax_write_le32(record + 20, checkpoint->restarts);
    return true;
}

unsigned ax_save_selection(const struct AxSaves *saves)
{
    unsigned selection = ax_read_le32(saves->bytes + SELECTED_SLOT);
    return selection <= AX_SAVE_SLOTS ? selection : 0;
}

void ax_save_select(struct AxSaves *saves, unsigned selection)
{
    if (selection <= AX_SAVE_SLOTS)
        ax_write_le32(saves->bytes + SELECTED_SLOT, selection);
}

unsigned ax_saved_mode(const struct AxSaves *saves, const struct AxLevelCatalog *catalog)
{
    unsigned mode = ax_read_le32(saves->bytes + SELECTED_MODE);
    return mode <= catalog->mode_count ? mode : 0;
}

void ax_set_saved_mode(struct AxSaves *saves, const struct AxLevelCatalog *catalog, unsigned mode)
{
    if (mode <= catalog->mode_count)
        ax_write_le32(saves->bytes + SELECTED_MODE, mode);
}
