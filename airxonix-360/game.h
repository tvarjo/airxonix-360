#ifndef AIRXONIX_GAME_H
#define AIRXONIX_GAME_H

#include "levels.h"

enum { AX_MAX_ACTORS = 24, AX_LEVEL_TIME = 60 * 1024, AX_BONUS_PARTICLES = 128 };
enum AxBonusKind { AX_POINTS, AX_TIME, AX_HEART, AX_SLOW, AX_SPEED, AX_MYSTERY, AX_BONUSES };

enum AxDirection { AX_STILL, AX_UP, AX_DOWN, AX_LEFT, AX_RIGHT };
enum AxEnemyType { AX_BALL, AX_HEAVY_BALL, AX_MINE, AX_PURSUER, AX_DIGGER };
enum AxMineMotion { AX_MINES_ROLL, AX_MINES_RISE };
enum AxEvent {
    AX_EVENT_NONE = 0, AX_EVENT_TRAIL = 1u << 0, AX_EVENT_CAPTURE = 1u << 1,
    AX_EVENT_LOST_LIFE = 1u << 2, AX_EVENT_LEVEL_CLEAR = 1u << 3,
    AX_EVENT_GAME_OVER = 1u << 4, AX_EVENT_BONUS = 1u << 5, AX_EVENT_BOUNCE = 1u << 6
};

struct AxEnemy {
    float x, y, dx, dy;
    float speed, altitude, segment;
    unsigned age;
    enum AxEnemyType type;
};

struct AxBonus {
    unsigned x, y, wait;
    float height;
    bool falling;
};

struct AxParticle {
    float x, y, z, vx, vy, vz;
};

struct AxBonusBurst {
    unsigned age;
    struct AxParticle particles[AX_BONUS_PARTICLES];
};

struct AxCraftPose {
    float x, y, z;
};

struct AxBonusPose {
    float x, y, z, angle, scale;
};

struct AxCrash {
    float x, y, z;
    float vx, vz;
    float spray_x, spray_y, spray_z;
    unsigned trail_count;
    bool struck;
};

struct AxGame {
    struct AxBoard board;
    struct AxEnemy enemies[AX_MAX_ACTORS];
    struct AxBonus bonuses[AX_BONUSES];
    struct AxBonusBurst bonus_bursts[AX_BONUSES];
    struct AxCrash crash;
    float heights[AX_FIELD_CELLS];
    uint16_t trail[AX_FIELD_CELLS];
    bool burning[AX_FIELD_CELLS];
    unsigned trail_count;
    unsigned enemy_count;
    unsigned filled;
    unsigned time_left;
    unsigned score;
    unsigned lives;
    unsigned score_tick, bonus_progress;
    unsigned burn_tick;
    unsigned last_bonus, bonus_spin, bonus_landed, bonus_crushed;
    uint32_t random_state;
    float motion;
    float slow_factor, capture_score, player_speed, craft_height;
    float craft_x, craft_z;
    int player_x, player_y;
    enum AxDirection direction;
    bool cutting;
    bool ended;
};

bool ax_game_begin(struct AxGame *game, const struct AxLevel *level, unsigned lives,
                   unsigned score, uint32_t seed);
unsigned ax_game_step(struct AxGame *game, enum AxDirection direction, unsigned elapsed);
unsigned ax_game_background(struct AxGame *game, unsigned elapsed, enum AxMineMotion mines,
                            struct AxCraftPose craft, bool finale);
void ax_game_after_crash(struct AxGame *game);
void ax_game_reset_mines(struct AxGame *game);
bool ax_game_bonus_pose(const struct AxGame *game, unsigned kind, struct AxBonusPose *pose);
unsigned ax_game_percent(const struct AxGame *game);
unsigned ax_game_close_trail(struct AxGame *game);

#endif
