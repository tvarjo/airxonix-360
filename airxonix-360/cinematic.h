#ifndef AIRXONIX_CINEMATIC_H
#define AIRXONIX_CINEMATIC_H

#include "game.h"

enum AxCinematicKind { AX_ARRIVAL, AX_CRASH, AX_LEVEL_COMPLETE, AX_CAMPAIGN_COMPLETE };
enum AxCinematicCue {
    AX_CUE_VOICE = 1u << 0, AX_CUE_IMPACT = 1u << 1, AX_CUE_DESCENT = 1u << 2,
    AX_CUE_GAME_OVER = 1u << 3, AX_CUE_WAITING = 1u << 4, AX_CUE_FINISHED = 1u << 5
};
enum { AX_IMPACT_PARTICLES = 480, AX_TRAIL_PARTICLES = 5120 };

struct AxCinematic {
    enum AxCinematicKind kind;
    unsigned age, impact_age, wait_age;
    unsigned trail_count;
    uint32_t trail_color;
    uint32_t random_state;
    float x, y, z, vx, vy, vz;
    float pitch, roll, camera_y, camera_z_offset;
    float light, color_fade;
    float spark_angle, spark_radius, rotor_angle;
    float debris_x, debris_y, debris_z, debris_angle;
    float strike_x, strike_z, impact_x, impact_z;
    float orb_radius, orb_angle, orbit_height;
    float banner_y, banner_rotation;
    bool visible, impacted, final_life, dropping, finishing, done;
    bool strike_flash;
    struct AxParticle trail[AX_TRAIL_PARTICLES];
    struct AxParticle impact[AX_IMPACT_PARTICLES];
};

void ax_cinematic_begin(struct AxCinematic *shot, enum AxCinematicKind kind,
                        const struct AxGame *game);
unsigned ax_cinematic_step(struct AxCinematic *shot, unsigned ticks, bool confirmed);

#endif
