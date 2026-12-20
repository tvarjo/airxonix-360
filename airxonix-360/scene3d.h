#ifndef AIRXONIX_SCENE3D_H
#define AIRXONIX_SCENE3D_H

#include "cinematic.h"

enum { AX_THEMES = 12 };

struct AxPauseView {
    float y;
    unsigned selection, pose_time;
    bool closing, quitting;
};

bool ax_scene_initialize(void);
unsigned ax_scene_game(const struct AxGame *game, const struct AxCinematic *shot,
                       const struct AxPauseView *pause, unsigned elapsed, unsigned theme);
unsigned ax_scene_menu(unsigned selection, unsigned elapsed);

#endif
