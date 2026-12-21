#ifndef AIRXONIX_SAVES_H
#define AIRXONIX_SAVES_H

#include "levels.h"

enum { AX_SAVE_BYTES = 284, AX_SAVE_SLOTS = 9 };

struct AxSaves {
    uint8_t bytes[AX_SAVE_BYTES];
};

struct AxCheckpoint {
    unsigned mode;
    unsigned level;
    unsigned score;
    unsigned lives;
    unsigned restarts;
};

struct AxPreferences {
    float difficulty;
    float effects;
    float music;
    bool voice;
};

void ax_saves_defaults(struct AxSaves *saves);
struct AxPreferences ax_read_preferences(const struct AxSaves *saves);
void ax_store_preferences(struct AxSaves *saves, const struct AxPreferences *preferences);
bool ax_save_get(const struct AxSaves *saves, const struct AxLevelCatalog *catalog,
                 unsigned slot, struct AxCheckpoint *checkpoint);
bool ax_save_set(struct AxSaves *saves, const struct AxLevelCatalog *catalog,
                 unsigned slot, const struct AxCheckpoint *checkpoint);
unsigned ax_save_selection(const struct AxSaves *saves);
void ax_save_select(struct AxSaves *saves, unsigned selection);
unsigned ax_saved_mode(const struct AxSaves *saves, const struct AxLevelCatalog *catalog);
void ax_set_saved_mode(struct AxSaves *saves, const struct AxLevelCatalog *catalog, unsigned mode);

#endif
