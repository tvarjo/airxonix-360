#include "cinematic.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

static const float angle_unit = 0.00306796157577f;
static const float spawn_x = 0.50156254f;
static const float spawn_z = 0.4015625f;
static const float surface_y = 0.008f;

static unsigned random_sample(struct AxCinematic *shot)
{
    shot->random_state = shot->random_state * 214013u + 2531011u;
    return (shot->random_state >> 16) & 0x7fffu;
}

static float signed_random(struct AxCinematic *shot, float factor)
{
    return ((int)(random_sample(shot) & 255u) - 128) * factor;
}

static float world(int tile)
{
    return 0.4015625f + tile * 0.003125f;
}

/* Original trail fragments and collision spray at 0x415660 and 0x4159d0. */
static void trail_particles(struct AxCinematic *shot, const struct AxGame *game)
{
    if (game->crash.struck) {
        shot->trail_count = 512;
        shot->trail_color = 0xff8f8fu;
        for (unsigned i = 0; i < shot->trail_count; ++i) {
            float speed = signed_random(shot, 9.0e-7f);
            float angle = (random_sample(shot) & 255u) * (6.28318530718f / 255.0f);
            float upward = (random_sample(shot) & 127u) * 2.0e-7f + 0.00015f;
            shot->trail[i] = (struct AxParticle){game->crash.spray_x,game->crash.spray_y,
                game->crash.spray_z,cosf(angle)*speed,upward,sinf(angle)*speed};
        }
        shot->strike_flash = true;
        return;
    }

    unsigned cells = game->crash.trail_count;
    if (cells == 0)
        return;
    if (cells > AX_TRAIL_PARTICLES / 10)
        cells = AX_TRAIL_PARTICLES / 10;
    unsigned density = 512u / cells;
    if (density < 10)
        density = 10;
    else if (density > 80)
        density = 80;
    shot->trail_color = 0xdfdf8fu;
    for (unsigned i = 0; i < cells; ++i) {
        unsigned position = game->trail[i];
        for (unsigned j = 0; j < density; ++j) {
            float vx = signed_random(shot, 3.0e-7f);
            float vy = (random_sample(shot) & 127u) * 1.0e-6f + 0.00008f;
            float vz = signed_random(shot, 3.0e-7f);
            shot->trail[shot->trail_count++] = (struct AxParticle){
                world(position % AX_FIELD_SIZE),0.001f,world(position / AX_FIELD_SIZE),vx,vy,vz};
        }
    }
}

static void advance_particles(struct AxParticle *particles, unsigned count, float ticks, float gravity)
{
    for (unsigned i = 0; i < count; ++i) {
        struct AxParticle *particle = particles + i;
        particle->x += particle->vx * ticks;
        particle->y += particle->vy * ticks;
        particle->z += particle->vz * ticks;
        particle->vy -= ticks * gravity;
    }
}

void ax_cinematic_begin(struct AxCinematic *shot, enum AxCinematicKind kind, const struct AxGame *game)
{
    memset(shot, 0, sizeof(*shot));
    shot->kind = kind;
    shot->random_state = game->random_state;
    shot->x = world(game->player_x);
    shot->z = world(game->player_y);
    shot->y = game->craft_height;
    shot->light = 1.0f;
    shot->color_fade = 1.0f;
    shot->visible = true;
    shot->pitch = 302 * angle_unit;
    shot->camera_y = 0.103f;
    shot->spark_radius = 0.0037f;
    switch (kind) {
    case AX_ARRIVAL:
        /* Starting descent, fade and camera from 0x41aff0. */
        shot->x = spawn_x;
        shot->z = 0.3921875f;
        shot->y = 0.19f;
        shot->vy = -0.0002f;
        shot->camera_y = 0.2304f;
        shot->pitch = 344 * angle_unit;
        shot->spark_radius = 0.0045f;
        shot->light = 0;
        break;
    case AX_CRASH:
        shot->x = game->crash.x;
        shot->y = game->crash.y;
        shot->z = game->crash.z;
        shot->strike_x = shot->x;
        shot->strike_z = shot->z;
        shot->vx = game->crash.vx;
        shot->vz = game->crash.vz;
        shot->vy = 0.00018f;
        shot->light = 0.8f;
        shot->final_life = game->lives == 0;
        shot->banner_y = -0.3f;
        trail_particles(shot, game);
        break;
    case AX_LEVEL_COMPLETE:
        shot->banner_y = -0.1f;
        break;
    case AX_CAMPAIGN_COMPLETE:
        shot->banner_y = -0.12f;
        shot->orbit_height = shot->y;
        shot->orb_radius = fmaxf(0.0001f, hypotf(shot->x - 0.5f, shot->z - 0.5f));
        shot->orb_angle = atan2f(shot->z - 0.5f, shot->x - 0.5f);
        break;
    }
}

static void crash_impact(struct AxCinematic *shot)
{
    shot->impact_age = shot->age;
    shot->impacted = true;
    shot->visible = false;
    shot->light = 0.55f;
    shot->debris_x = shot->x;
    shot->impact_x = shot->x;
    shot->debris_y = 0.015f;
    shot->debris_z = shot->z;
    shot->impact_z = shot->z;
    shot->vx = (spawn_x - shot->x) * 0.0007f;
    shot->vz = (spawn_z - shot->z) * 0.0007f;
    /* Original three groups of 160 fragments at 0x416640 and 0x4166d0. */
    for (unsigned i = 0; i < AX_IMPACT_PARTICLES; ++i) {
        float vx = signed_random(shot, 5.0e-7f);
        float vy = (random_sample(shot) & 127u) * 1.5e-6f;
        float vz = signed_random(shot, 5.0e-7f);
        shot->impact[i] = (struct AxParticle){shot->x,shot->y,shot->z,vx,vy,vz};
    }
}

static float approach(float position, float limit, float velocity, float ticks)
{
    float next = position + ticks * velocity;
    return (limit - next) * velocity < 0 ? limit : next;
}

/* Transcribes the countdown and pose changes in 0x41a250. */
static unsigned step_crash(struct AxCinematic *shot, unsigned previous, float ticks, bool confirmed)
{
    unsigned cues = 0;
    shot->camera_y = 0.103f;
    shot->light = fminf(1.0f, shot->light + ticks * 0.00028f);
    if (previous <= 150 && shot->age > 150)
        cues |= AX_CUE_VOICE;
    if (!shot->impacted) {
        shot->y += ticks * shot->vy;
        shot->x = fminf(0.61f, fmaxf(0.39f, shot->x + ticks * shot->vx));
        shot->z = fminf(0.61f, fmaxf(0.39f, shot->z + ticks * shot->vz));
        shot->camera_y += (shot->y - surface_y) * 0.5f;
        shot->vy -= ticks * 3.5e-7f;
        if (shot->y < surface_y) {
            crash_impact(shot);
            cues |= AX_CUE_IMPACT;
        }
    }
    if (shot->impacted) {
        unsigned impact_ticks = shot->age - shot->impact_age;
        float shake_strength = fmaxf(0, 13.0f - impact_ticks * 0.01f);
        shot->roll = sinf(impact_ticks * 0.01f) * shake_strength * angle_unit;
        if (shot->age <= 3000) {
            shot->x = approach(shot->x, spawn_x, shot->vx, ticks);
            shot->z = approach(shot->z, spawn_z, shot->vz, ticks);
            shot->debris_y += ticks * 0.00005f;
            shot->debris_z -= ticks * 0.00003f;
            shot->debris_angle += ticks * 0.007f;
        }
        advance_particles(shot->impact, AX_IMPACT_PARTICLES, ticks, 1.5e-7f);
    }
    if (shot->age < 2500)
        advance_particles(shot->trail, shot->trail_count, ticks, 3.5e-7f);
    shot->spark_radius = 0.0057f;
    if (shot->final_life) {
        shot->roll += fminf(2048, shot->age) * angle_unit;
        if (shot->age > 3000) {
            if (previous <= 3000)
                cues |= AX_CUE_GAME_OVER;
            shot->banner_rotation += ticks * 0.003f;
            shot->banner_y = fminf(-0.03f, shot->banner_y + ticks * 0.0003f);
            shot->color_fade = (165.0f - shot->banner_y * 300.0f) / 255.0f;
        }
        if (shot->age > 4000) {
            if (previous <= 4000)
                cues |= AX_CUE_WAITING;
            if (shot->age > 64000 || (previous > 4000 && confirmed))
                cues |= AX_CUE_FINISHED;
        }
    } else if (shot->age > 3000) {
        if (!shot->dropping) {
            shot->dropping = true;
            shot->visible = true;
            shot->x = spawn_x;
            shot->z = spawn_z;
            shot->y = 0.1f;
            cues |= AX_CUE_DESCENT;
        }
        shot->y = fmaxf(surface_y, shot->y - ticks * 0.00009f);
        shot->spark_radius = 0.0037f;
        if (shot->age > 4000)
            cues |= AX_CUE_FINISHED;
    }
    return cues;
}

unsigned ax_cinematic_step(struct AxCinematic *shot, unsigned ticks, bool confirmed)
{
    if (shot->done)
        return 0;
    unsigned previous = shot->age;
    shot->age += ticks;
    shot->rotor_angle -= fminf(1.5707964f, ticks * 0.04f);
    static const float spark_speed[] = {0.005f, 0.007f, 0.013f, 0.013f};
    shot->spark_angle += ticks * spark_speed[shot->kind];
    unsigned cues = 0;
    switch (shot->kind) {
    case AX_ARRIVAL:
        if (shot->y > surface_y) {
            shot->y = fmaxf(surface_y, shot->y + ticks * shot->vy);
            shot->vy += ticks * 1.05e-7f;
        }
        shot->light = fminf(1.0f, shot->light + ticks * (0.17241378f / 255.0f));
        shot->pitch = (int)(302 + (1 - shot->light) * 42.5f) * angle_unit;
        shot->camera_y = (shot->y - surface_y) * 0.7f + 0.103f;
        if (shot->age >= 1480)
            cues |= AX_CUE_FINISHED;
        break;
    case AX_CRASH:
        cues = step_crash(shot, previous, (float)ticks, confirmed);
        break;
    case AX_LEVEL_COMPLETE:
        shot->banner_y = fminf(-0.038f, shot->banner_y + ticks * 0.00008f);
        shot->y += ticks * 0.000022f;
        shot->camera_y = (shot->y - 0.013f) * 0.5f + 0.103f;
        shot->light = shot->age >= 4000 ? 0 : fminf(1.0f, (4000 - shot->age) / 2550.0f);
        if (previous <= 1000 && shot->age > 1000)
            cues |= AX_CUE_VOICE;
        if (shot->age > 4000)
            cues |= AX_CUE_FINISHED;
        break;
    case AX_CAMPAIGN_COMPLETE:
        if (shot->orbit_height < 0.1f) {
            shot->orbit_height = fminf(0.1f, shot->orbit_height + ticks * 0.00002f);
        } else {
            unsigned previous_wait = shot->wait_age;
            shot->wait_age += ticks;
            if (previous_wait <= 7000 && shot->wait_age > 7000)
                cues |= AX_CUE_WAITING;
            if ((previous_wait > 7000 && confirmed) || shot->wait_age > 90000)
                shot->finishing = true;
        }
        shot->y = fminf(shot->orbit_height, 0.04f);
        shot->banner_y = fminf(-0.033f, shot->banner_y + ticks * (shot->finishing ? -0.00003f : 0.00002f));
        float target_roll = (shot->x - 0.5f) * 150 * angle_unit;
        float roll_step = ticks * 0.01f * angle_unit;
        shot->roll = fminf(shot->roll + roll_step, fmaxf(shot->roll - roll_step, target_roll));
        shot->orb_angle -= ticks * 0.0004f;
        shot->x = 0.5f + cosf(shot->orb_angle) * shot->orb_radius;
        shot->z = 0.5f + sinf(shot->orb_angle) * shot->orb_radius;
        shot->camera_y = (shot->orbit_height - 0.013f) * 0.5f + 0.103f;
        shot->camera_z_offset = -(shot->orbit_height - surface_y);
        if (shot->finishing) {
            shot->light = fmaxf(0.0f, shot->light - ticks * (0.1f / 255.0f));
            if (shot->light <= 0.0f)
                cues |= AX_CUE_FINISHED;
        } else if (shot->light > 200.0f / 255.0f) {
            shot->light -= ticks * (0.05f / 255.0f);
        }
        break;
    }
    shot->done = (cues & AX_CUE_FINISHED) != 0;
    return cues;
}
