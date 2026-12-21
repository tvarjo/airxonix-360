#include "game.h"

#include <math.h>
#include <string.h>

enum { OUTSIDE_MIN = -4, OUTSIDE_MAX = AX_FIELD_SIZE + 3 };

static const int motion_x[] = {0, 0, 0, -1, 1};
static const int motion_y[] = {0, 1, -1, 0, 0};
static const float cell_width = 0.003125f;
static const float surface_height = 0.008f;
static const float bonus_start_height = 0.105f;

static float craft_world(int cell)
{
    return 0.4015625f + cell * cell_width;
}

static float bonus_world(unsigned cell)
{
    return 0.40153846f + cell * cell_width;
}

static bool inside(int x, int y)
{
    return x >= 0 && x < AX_FIELD_SIZE && y >= 0 && y < AX_FIELD_SIZE;
}

static unsigned cell_index(int x, int y)
{
    return (unsigned)y * AX_FIELD_SIZE + (unsigned)x;
}

static uint8_t cell(const struct AxGame *game, int x, int y)
{
    return inside(x, y) ? game->board.cells[cell_index(x, y)] : AX_FILLED;
}

static uint32_t random_value(struct AxGame *game)
{
    game->random_state = game->random_state * 214013u + 2531011u;
    return (game->random_state >> 16) & 0x7fffu;
}

static float distance_squared(float dx, float dy)
{
    return dx * dx + dy * dy;
}

static void digger_turn(struct AxGame *game, struct AxEnemy *enemy)
{
    enemy->segment = (0.04f + (random_value(game) & 31u) * 0.0008f) * 320.0f;
    unsigned direction = 1 + (random_value(game) & 3u);
    enemy->dx = motion_x[direction] * enemy->speed;
    enemy->dy = motion_y[direction] * enemy->speed;
}

static bool open_spawn(const struct AxGame *game, int x, int y)
{
    if (x < 4 || x > 59 || y < 4 || y > 59)
        return false;
    for (int dy = -3; dy <= 3; ++dy) {
        for (int dx = -3; dx <= 3; ++dx) {
            if (dx * dx + dy * dy < 16 && cell(game, x + dx, y + dy) != AX_OPEN)
                return false;
        }
    }
    for (unsigned i = 0; i < game->enemy_count; ++i) {
        if (distance_squared(game->enemies[i].x - x, game->enemies[i].y - y) < 25.0f)
            return false;
    }
    return true;
}

static void reset_mine(struct AxEnemy *mine, float height)
{
    mine->x = 32.0f;
    mine->y = 65.0f;
    mine->altitude = height;
}

/* Original ball and mine placement at 0x414240 and 0x414e70. */
static bool spawn_enemy(struct AxGame *game, enum AxEnemyType type, unsigned speed, unsigned ordinal)
{
    if (game->enemy_count >= AX_MAX_ACTORS)
        return false;
    struct AxEnemy enemy = { .type = type };
    if (type == AX_PURSUER || type == AX_DIGGER) {
        enemy.speed = speed * 0.00064f;
        if (type == AX_PURSUER) {
            enemy.x = enemy.y = 32.0f;
            enemy.altitude = 0.25f;
        } else {
            float initial_segment = (0.04f + (random_value(game) & 31u) * 0.0008f) * 320.0f;
            enemy.x = 16.0f + (random_value(game) & 31u) * (32.0f / 31.0f);
            enemy.y = 16.0f + (random_value(game) & 31u) * (32.0f / 31.0f);
            unsigned direction = 1 + (random_value(game) & 3u);
            enemy.dx = motion_x[direction] * enemy.speed;
            enemy.dy = motion_y[direction] * enemy.speed;
            enemy.segment = initial_segment;
        }
        game->enemies[game->enemy_count++] = enemy;
        return true;
    }
    float angle;
    if (type == AX_MINE) {
        angle = ((int)(random_value(game) & 31u) - 15) * 0.02f + 0.7853982f;
        reset_mine(&enemy, 0.5f + ordinal * 0.2f);
    } else {
        float base = (random_value(game) & 31u) * 0.024543693f + 0.3926991f;
        angle = base + (random_value(game) & 3u) * 1.5707964f;
        unsigned attempts = 0;
        do {
            enemy.x = (float)(random_value(game) & 63u);
            enemy.y = (float)(random_value(game) & 63u);
        } while (!open_spawn(game, (int)enemy.x, (int)enemy.y) && ++attempts < 25000);
        if (attempts == 25000)
            return false;
        random_value(game);
        random_value(game);
    }

    enemy.dx = cosf(angle) * speed * 0.002f;
    enemy.dy = sinf(angle) * speed * 0.002f;
    if (type == AX_MINE && ordinal % 2 == 0)
        enemy.dx = -enemy.dx;
    game->enemies[game->enemy_count++] = enemy;
    return true;
}

/* One timer per original powerup slot, including the capture-triggered heart. */
static void respawn_bonus(struct AxGame *game, unsigned kind)
{
    static const unsigned minimum[] = {16000, 12000, 1000000, 10000, 10000, 9000};
    static const unsigned spacing[] = {1200, 1100, 0, 800, 1000, 1200};
    unsigned x, y;
    unsigned tries = 0;
    bool overlaps;
    do {
        x = random_value(game) & 63u;
        y = random_value(game) & 63u;
        overlaps = false;
        for (unsigned i = 0; i < AX_BONUSES; ++i) {
            if (i != kind && distance_squared((float)x - game->bonuses[i].x,
                                              (float)y - game->bonuses[i].y) < 25.0f) {
                overlaps = true;
                break;
            }
        }
    } while (overlaps && ++tries < 4096);

    unsigned wait = minimum[kind];
    if (spacing[kind] != 0)
        wait += (random_value(game) & 7u) * spacing[kind];
    if (kind == AX_TIME && wait > game->time_left)
        wait = game->time_left / 2;
    game->bonuses[kind] = (struct AxBonus){.x = x, .y = y, .wait = wait,
                                         .height = bonus_start_height};
}

bool ax_game_begin(struct AxGame *game, const struct AxLevel *level, unsigned lives,
                   unsigned score, uint32_t seed)
{
    memset(game, 0, sizeof(*game));
    if (!ax_board_init(&game->board, level) || lives == 0)
        return false;
    game->filled = game->board.initially_filled;
    game->time_left = AX_LEVEL_TIME;
    game->player_x = 32;
    game->player_y = -2;
    game->slow_factor = 1.0f;
    game->player_speed = 0.03f;
    game->craft_height = surface_height;
    game->craft_x = craft_world(game->player_x);
    game->craft_z = craft_world(game->player_y);
    for (unsigned i = 0; i < AX_FIELD_CELLS; ++i)
        game->heights[i] = game->board.cells[i] == AX_FILLED ? surface_height : 0;
    game->capture_score = ((level->pursuer_speed + level->digger_speed) * 3.0f +
        level->heavy_ball_count * level->ball_speed * 1.5f +
        level->mine_count * level->mine_speed * 0.7f +
        level->ball_count * level->ball_speed + 10.0f) * 0.05f;
    game->lives = lives;
    game->score = score;
    game->random_state = seed;
    for (unsigned i = 0; i < level->ball_count; ++i)
        if (!spawn_enemy(game, AX_BALL, level->ball_speed, i))
            return false;
    for (unsigned i = 0; i < level->heavy_ball_count; ++i)
        if (!spawn_enemy(game, AX_HEAVY_BALL, level->ball_speed, i))
            return false;
    for (unsigned i = 0; i < level->mine_count; ++i)
        if (!spawn_enemy(game, AX_MINE, level->mine_speed, i))
            return false;
    if (level->pursuer_speed && !spawn_enemy(game, AX_PURSUER, level->pursuer_speed, 0))
        return false;
    if (level->digger_speed && !spawn_enemy(game, AX_DIGGER, level->digger_speed, 0))
        return false;
    for (unsigned i = 0; i < AX_BONUSES; ++i) {
        respawn_bonus(game, i);
        game->bonus_bursts[i].age = 2500;
    }
    return true;
}

static void push_open(const struct AxGame *game, bool reachable[AX_FIELD_CELLS],
                      uint16_t queue[AX_FIELD_CELLS], unsigned *write, int x, int y)
{
    if (!inside(x, y))
        return;
    unsigned offset = cell_index(x, y);
    if (!reachable[offset] && game->board.cells[offset] == AX_OPEN) {
        reachable[offset] = true;
        queue[(*write)++] = (uint16_t)offset;
    }
}

/* Preserve the regions reachable from balls, as at 0x416870 and 0x416800. */
unsigned ax_game_close_trail(struct AxGame *game)
{
    bool reachable[AX_FIELD_CELLS] = {0};
    uint16_t queue[AX_FIELD_CELLS];
    unsigned write = 0;
    unsigned before = game->filled;
    for (unsigned i = 0; i < game->trail_count; ++i) {
        unsigned offset = game->trail[i];
        if (game->burning[i])
            game->board.cells[offset] = AX_OPEN;
        else {
            game->board.cells[offset] = AX_FILLED;
            ++game->filled;
        }
    }
    for (unsigned i = 0; i < game->enemy_count; ++i) {
        const struct AxEnemy *enemy = &game->enemies[i];
        if (enemy->type == AX_BALL || enemy->type == AX_HEAVY_BALL || enemy->type == AX_DIGGER)
            push_open(game, reachable, queue, &write, (int)enemy->x, (int)enemy->y);
    }
    for (unsigned read = 0; read < write; ++read) {
        int x = queue[read] % AX_FIELD_SIZE;
        int y = queue[read] / AX_FIELD_SIZE;
        for (unsigned direction = AX_UP; direction <= AX_RIGHT; ++direction)
            push_open(game, reachable, queue, &write, x + motion_x[direction], y + motion_y[direction]);
    }
    for (unsigned i = 0; i < AX_FIELD_CELLS; ++i) {
        if (game->board.cells[i] == AX_OPEN && !reachable[i]) {
            game->board.cells[i] = AX_FILLED;
            ++game->filled;
        }
    }
    game->trail_count = 0;
    game->cutting = false;
    game->burn_tick = 0;
    return game->filled - before;
}

unsigned ax_game_percent(const struct AxGame *game)
{
    if (game->filled <= game->board.initially_filled)
        return 0;
    unsigned percent = (game->filled - game->board.initially_filled) * 100u /
                       game->board.capture_target;
    return percent < 100 ? percent : 100;
}

static void schedule_heart(struct AxGame *game)
{
    if (game->lives > 0 && game->bonus_progress > game->lives * 400) {
        game->bonus_progress = 0;
        if (game->bonuses[AX_HEART].wait > 1000)
            game->bonuses[AX_HEART].wait = 1000;
    }
}

static unsigned lose_life(struct AxGame *game, float vx, float vz)
{
    game->crash = (struct AxCrash){
        .x = game->craft_x,
        .y = game->craft_height,
        .z = game->craft_z,
        .vx = vx, .vz = vz, .trail_count = game->trail_count
    };
    for (unsigned i = 0; i < game->trail_count; ++i)
        game->board.cells[game->trail[i]] = AX_OPEN;
    game->trail_count = 0;
    game->cutting = false;
    game->direction = AX_STILL;
    game->motion = 0.0f;
    game->burn_tick = 0;
    game->player_x = 32;
    game->player_y = 0;
    game->craft_height = surface_height;
    game->craft_x = craft_world(game->player_x);
    game->craft_z = craft_world(game->player_y);
    if (game->time_left < AX_LEVEL_TIME / 2)
        game->time_left = AX_LEVEL_TIME / 2;
    game->ended = --game->lives == 0;
    schedule_heart(game);
    return AX_EVENT_LOST_LIFE | (game->ended ? AX_EVENT_GAME_OVER : 0);
}

static unsigned lose_trail(struct AxGame *game)
{
    return lose_life(game, motion_x[game->direction] * 0.00003f,
                     motion_y[game->direction] * 0.00003f);
}

static unsigned lose_collision(struct AxGame *game, const struct AxEnemy *enemy, float speed)
{
    float x = game->player_x - enemy->x;
    float z = game->player_y - enemy->y;
    float length = sqrtf(x * x + z * z);
    if (length > 0) {
        x *= speed / length;
        z *= speed / length;
    }
    unsigned events = lose_life(game, x, z);
    game->crash.struck = true;
    game->crash.spray_x = 0.4015625f + enemy->x * 0.003125f;
    game->crash.spray_y = enemy->type == AX_MINE ? 0.008f : enemy->altitude;
    game->crash.spray_z = 0.4015625f + enemy->y * 0.003125f;
    return events;
}

static unsigned move_player(struct AxGame *game, enum AxDirection direction)
{
    if (direction == AX_STILL || (game->cutting &&
        motion_x[direction] * motion_x[game->direction] +
        motion_y[direction] * motion_y[game->direction] < 0))
        direction = game->cutting ? game->direction : AX_STILL;
    if (direction == AX_STILL)
        return AX_EVENT_NONE;

    int x = game->player_x + motion_x[direction];
    int y = game->player_y + motion_y[direction];
    if (x < OUTSIDE_MIN || x > OUTSIDE_MAX || y < OUTSIDE_MIN || y > OUTSIDE_MAX)
        return AX_EVENT_NONE;
    uint8_t destination = cell(game, x, y);
    unsigned events = AX_EVENT_NONE;
    game->direction = direction;
    if (destination == AX_TRAIL)
        return lose_trail(game);
    if (destination == AX_OPEN) {
        uint16_t offset = (uint16_t)cell_index(x, y);
        game->board.cells[offset] = AX_TRAIL;
        game->burning[game->trail_count] = false;
        game->trail[game->trail_count++] = offset;
        if (!game->cutting)
            events |= AX_EVENT_TRAIL;
        game->cutting = true;
    } else if (game->cutting) {
        unsigned captured = ax_game_close_trail(game);
        game->score += (unsigned)lrintf(captured * game->capture_score);
        game->bonus_progress += captured;
        schedule_heart(game);
        events |= AX_EVENT_CAPTURE;
        if (ax_game_percent(game) == 100) {
            game->score += game->time_left * 50 / 1000;
            game->ended = true;
            events |= AX_EVENT_LEVEL_CLEAR;
        }
    }
    game->player_x = x;
    game->player_y = y;
    return events;
}

static unsigned obstacle(const struct AxGame *game, int x, int y, enum AxEnemyType type)
{
    if (x < OUTSIDE_MIN || x > OUTSIDE_MAX || y < OUTSIDE_MIN || y > OUTSIDE_MAX)
        return AX_FILLED;
    if (type == AX_MINE)
        return cell(game, x, y) == AX_FILLED ? 0u : AX_FILLED;
    if (x <= 0 || y <= 0 || x >= AX_FIELD_SIZE - 1 || y >= AX_FIELD_SIZE - 1)
        return AX_FILLED;
    unsigned mask = 0;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (dx || dy)
                mask |= cell(game, x + dx, y + dy);
    return mask;
}

static void mark_trail(struct AxGame *game, int x, int y)
{
    for (unsigned i = 0; i < game->trail_count; ++i) {
        int dx = (int)(game->trail[i] % AX_FIELD_SIZE) - x;
        int dy = (int)(game->trail[i] / AX_FIELD_SIZE) - y;
        if (dx > -2 && dx < 2 && dy > -2 && dy < 2)
            game->burning[i] = true;
    }
}

static void erode_cell(struct AxGame *game, int x, int y)
{
    unsigned offset = cell_index(x, y);
    if (game->board.cells[offset] == AX_FILLED) {
        --game->filled;
        unsigned penalty = (unsigned)lrintf(game->capture_score);
        game->score -= game->score < penalty ? game->score : penalty;
        if (game->bonus_progress)
            --game->bonus_progress;
        game->board.cells[offset] = AX_OPEN;
    }
}

static void ball_erosion(struct AxGame *game, int x, int y)
{
    x = x < 2 ? 2 : x > 61 ? 61 : x;
    y = y < 2 ? 2 : y > 61 ? 61 : y;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (dx || dy)
                erode_cell(game, x + dx, y + dy);
}

static bool move_pursuer(struct AxGame *game, struct AxEnemy *enemy, unsigned elapsed, bool contact)
{
    enemy->age += elapsed;
    if ((enemy->age & 0x13ffu) < 0xc00u) {
        float dx = game->player_x - enemy->x;
        float dy = game->player_y - enemy->y;
        float distance = sqrtf(distance_squared(dx, dy));
        if (distance > 0.0f) {
            enemy->dx = dx * enemy->speed / distance;
            enemy->dy = dy * enemy->speed / distance;
        }
    }
    float direction = contact ? 1.0f : -1.0f;
    enemy->x += elapsed * game->slow_factor * enemy->dx * direction;
    enemy->y += elapsed * game->slow_factor * enemy->dy * direction;
    enemy->altitude = fmaxf(0.022f, enemy->altitude - elapsed * 0.00004f);
    if (!contact || enemy->altitude >= 0.025f ||
        distance_squared(enemy->x - game->player_x, enemy->y - game->player_y) >= 10.24f)
        return false;

    return true;
}

/* Translates the cardinal path and 4x4 field clearing of 0x4135e0. */
static void move_digger(struct AxGame *game, struct AxEnemy *enemy, unsigned elapsed)
{
    float distance = elapsed * game->slow_factor;
    enemy->segment -= distance * enemy->speed;
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        float x = enemy->x + distance * enemy->dx;
        float y = enemy->y + distance * enemy->dy;
        if (enemy->segment >= 0 && x >= 3.2f && x <= 60.8f && y >= 3.2f && y <= 60.8f) {
            enemy->x = x;
            enemy->y = y;
            break;
        }
        digger_turn(game, enemy);
    }
    int x = (int)enemy->x;
    int y = (int)enemy->y;
    for (int dy = -1; dy <= 2; ++dy) {
        for (int dx = -1; dx <= 2; ++dx) {
            if (cell(game, x + dx, y + dy) == AX_TRAIL)
                mark_trail(game, x + dx, y + dy);
            erode_cell(game, x + dx, y + dy);
        }
    }
}

static void exchange_speed(float position, float other_position, float *speed, float *other_speed)
{
    if ((position > other_position && *speed < *other_speed) ||
        (position < other_position && *speed > *other_speed)) {
        float previous = *speed;
        *speed = *other_speed;
        *other_speed = previous;
    }
}

static unsigned move_enemies(struct AxGame *game, unsigned elapsed, bool contact,
                             enum AxMineMotion mines)
{
    unsigned events = 0;
    unsigned mine_index = 0;
    for (unsigned i = 0; i < game->enemy_count; ++i) {
        struct AxEnemy *enemy = &game->enemies[i];
        bool mine = enemy->type == AX_MINE;
        unsigned mine_ordinal = mine_index;
        if (mine) {
            ++mine_index;
            if (mines == AX_MINES_RISE) {
                enemy->altitude += elapsed * 0.00015f;
                continue;
            }
            if (contact && enemy->altitude < 0.015f &&
                distance_squared(enemy->x - game->player_x, enemy->y - game->player_y) < 5.0f) {
                unsigned crash = lose_collision(game, enemy, 0.00007f);
                reset_mine(enemy, 1.7f);
                return events | crash;
            }
            if (enemy->altitude > 0) {
                enemy->altitude = fmaxf(0, enemy->altitude - elapsed * 0.0001f);
                continue;
            }
        }
        if (enemy->type == AX_DIGGER) {
            move_digger(game, enemy, elapsed);
            continue;
        }
        if (enemy->type == AX_PURSUER) {
            if (move_pursuer(game, enemy, elapsed, contact)) {
                unsigned crash = lose_collision(game, enemy, 0.0001f);
                enemy->x = 32;
                enemy->y = 64;
                enemy->altitude = 0.25f;
                return events | crash;
            }
            continue;
        }
        for (unsigned j = i + 1; j < game->enemy_count; ++j) {
            struct AxEnemy *other = &game->enemies[j];
            if (other->type <= AX_MINE && mine == (other->type == AX_MINE) && other->altitude == 0 &&
                distance_squared(enemy->x - other->x, enemy->y - other->y) < (mine ? 6.0f : 9.0f)) {
                exchange_speed(enemy->x, other->x, &enemy->dx, &other->dx);
                exchange_speed(enemy->y, other->y, &enemy->dy, &other->dy);
            }
        }
        for (unsigned time = 0; time < elapsed; time += 2) {
            int x = (int)floorf(enemy->x);
            int y = (int)floorf(enemy->y);
            int next_x = (int)floorf(enemy->x + enemy->dx * game->slow_factor);
            int next_y = (int)floorf(enemy->y + enemy->dy * game->slow_factor);
            unsigned mask = obstacle(game, next_x, next_y, enemy->type);
            if ((next_x != x || next_y != y) && mask) {
                if (mask & AX_TRAIL)
                    mark_trail(game, next_x, next_y);
                bool bounce_x = next_x != x;
                bool bounce_y = next_y != y;
                if (bounce_x && bounce_y) {
                    if (!obstacle(game, x, next_y, enemy->type))
                        bounce_y = false;
                    else if (!obstacle(game, next_x, y, enemy->type))
                        bounce_x = false;
                }
                if (bounce_x)
                    enemy->dx = -enemy->dx;
                if (bounce_y)
                    enemy->dy = -enemy->dy;
                if (enemy->type == AX_BALL)
                    ball_erosion(game, x, y);
                else if (enemy->type == AX_HEAVY_BALL)
                    ball_erosion(game, next_x, next_y);
                events |= AX_EVENT_BOUNCE;
            }
            enemy->x += enemy->dx * game->slow_factor;
            enemy->y += enemy->dy * game->slow_factor;
        }
        if (mine && obstacle(game, (int)floorf(enemy->x), (int)floorf(enemy->y), AX_MINE))
            reset_mine(enemy, 0.1f + mine_ordinal * 0.2f);
    }
    return events;
}

/* program.exe 0x414f30 restages the mines after both arrival and respawn. */
void ax_game_reset_mines(struct AxGame *game)
{
    unsigned mine = 0;
    for (unsigned i = 0; i < game->enemy_count; ++i) {
        struct AxEnemy *enemy = &game->enemies[i];
        if (enemy->type == AX_MINE)
            reset_mine(enemy, 0.1f + mine++ * 0.2f);
    }
}

void ax_game_after_crash(struct AxGame *game)
{
    ax_game_reset_mines(game);
    if (game->bonuses[AX_HEART].wait > 1000)
        respawn_bonus(game, AX_HEART);
}

static bool advance_burn(struct AxGame *game, unsigned elapsed)
{
    game->burn_tick += elapsed;
    while (game->burn_tick >= 17) {
        game->burn_tick -= 17;
        if (game->trail_count == 0)
            continue;
        for (unsigned i = 1; i < game->trail_count; ++i)
            game->burning[i - 1] |= game->burning[i];
        if (game->burning[game->trail_count >= 2 ? game->trail_count - 2 : 0])
            return true;
        for (unsigned i = game->trail_count - 1; i > 0; --i)
            game->burning[i] |= game->burning[i - 1];
    }
    return false;
}

static void advance_field_heights(struct AxGame *game, unsigned elapsed)
{
    /* FUN_004169b0 raises new ground at 0.00002 world units per millisecond. */
    for (unsigned i = 0; i < AX_FIELD_CELLS; ++i)
        game->heights[i] = game->board.cells[i] == AX_FILLED ?
            fminf(surface_height, game->heights[i] + elapsed * 0.00002f) : 0;
}

static float bonus_ground(const struct AxGame *game, const struct AxBonus *bonus)
{
    if (bonus->x < 2 || bonus->x > 62 || bonus->y < 2 || bonus->y > 62)
        return surface_height;
    float height = 0;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (dx != 0 || dy != 0)
                height = fmaxf(height, game->heights[cell_index((int)bonus->x + dx, (int)bonus->y + dy)]);
    return height;
}

static bool bonus_hit_by_enemy(const struct AxGame *game, float x, float height, float z)
{
    if (height >= 0.01f)
        return false;
    for (unsigned i = 0; i < game->enemy_count; ++i) {
        const struct AxEnemy *enemy = &game->enemies[i];
        if (enemy->type == AX_PURSUER || (enemy->type != AX_MINE && height >= 0.004f))
            continue;
        if (distance_squared(x - (0.4f + enemy->x * cell_width),
                             z - (0.4f + enemy->y * cell_width)) < 0.000025f)
            return true;
    }
    return false;
}

static unsigned take_bonus(struct AxGame *game, unsigned kind)
{
    unsigned effect = kind;
    if (kind == AX_MYSTERY) {
        effect = (random_value(game) >> 2) & 7u;
        if (effect == AX_HEART)
            effect = 8;
        else if (effect == AX_SLOW && (random_value(game) & 31u) < 10 && game->lives < 5)
            effect = AX_HEART;
    }
    switch (effect) {
    case AX_POINTS: game->score += 1000; break;
    case AX_TIME: game->time_left += 15000; break;
    case AX_HEART: ++game->lives; break;
    case AX_SLOW: game->slow_factor = 0.3f; break;
    case AX_SPEED: game->player_speed = 0.043f; break;
    case AX_MYSTERY: game->player_speed = 0.012f; break;
    }
    game->last_bonus = effect;
    respawn_bonus(game, kind);
    return AX_EVENT_BONUS;
}

static void burst_bonus(struct AxGame *game, unsigned kind, float x, float y, float z)
{
    struct AxBonusBurst *burst = &game->bonus_bursts[kind];
    burst->age = 0;
    for (unsigned i = 0; i < AX_BONUS_PARTICLES; ++i) {
        float vx = ((int)(random_value(game) & 255u) - 128) * 4e-7f;
        float vy = (random_value(game) & 127u) * 1e-6f;
        float vz = ((int)(random_value(game) & 255u) - 128) * 4e-7f;
        burst->particles[i] = (struct AxParticle){x, y, z, vx, vy, vz};
    }
    game->bonus_crushed |= 1u << kind;
}

static void advance_bonus_burst(struct AxBonusBurst *burst, unsigned elapsed)
{
    if (burst->age >= 2500)
        return;
    burst->age += elapsed;
    for (unsigned i = 0; i < AX_BONUS_PARTICLES; ++i) {
        struct AxParticle *p = &burst->particles[i];
        p->x += p->vx * elapsed;
        p->y += p->vy * elapsed;
        p->z += p->vz * elapsed;
        p->vy -= elapsed * 1e-7f;
    }
}

/* Original drop, pickup and destruction checks at 0x415fc0. */
static unsigned update_bonuses(struct AxGame *game, unsigned elapsed, struct AxCraftPose craft, bool finale)
{
    unsigned events = 0;
    game->slow_factor = fminf(1.0f, game->slow_factor + 0.0001f * elapsed);
    if (game->player_speed < 0.03f)
        game->player_speed = fminf(0.03f, game->player_speed + 0.0000018f * elapsed);
    else if (game->player_speed > 0.03f)
        game->player_speed = fmaxf(0.03f, game->player_speed - 0.0000016f * elapsed);
    game->bonus_spin += elapsed * 2;
    for (unsigned kind = 0; kind < AX_BONUSES; ++kind) {
        struct AxBonus *bonus = &game->bonuses[kind];
        advance_bonus_burst(&game->bonus_bursts[kind], elapsed);
        if (finale && bonus->wait > 1000)
            bonus->wait = 400 + (random_value(game) & 63u) * 8;
        if (bonus->wait > 0) {
            bonus->wait -= bonus->wait < elapsed ? bonus->wait : elapsed;
            continue;
        }
        float x = bonus_world(bonus->x);
        float z = bonus_world(bonus->y);
        float ground = bonus_ground(game, bonus);
        if (finale && bonus->height < 0.01f) {
            burst_bonus(game, kind, x, bonus->height, z);
            respawn_bonus(game, kind);
            continue;
        }
        if (bonus->height > ground) {
            bonus->height = fmaxf(ground, bonus->height - elapsed * 0.0001f);
            bonus->falling = true;
        } else {
            bonus->height = ground;
            if (bonus->falling)
                game->bonus_landed |= 1u << kind;
            bonus->falling = false;
        }
        if (bonus->height < 0.012f && craft.y < 0.03f &&
            distance_squared(x - craft.x, z - craft.z) < 0.000049f)
            events |= take_bonus(game, kind);
        else if (bonus_hit_by_enemy(game, x, bonus->height, z)) {
            burst_bonus(game, kind, x, bonus->height, z);
            respawn_bonus(game, kind);
        }
    }
    return events;
}

bool ax_game_bonus_pose(const struct AxGame *game, unsigned kind, struct AxBonusPose *pose)
{
    const struct AxBonus *bonus = &game->bonuses[kind];
    if (bonus->wait > 0 || bonus->height >= bonus_start_height)
        return false;
    const float angle_unit = 0.00306796157577f;
    unsigned spin = game->bonus_spin;
    float scale = 1;
    if (kind == AX_HEART) {
        scale = 0.7f + 0.5f * sinf(((spin * 3 >> 2) & 1023u) * angle_unit);
        spin >>= 1;
    }
    *pose = (struct AxBonusPose){bonus_world(bonus->x), bonus->height + 0.007f,
                               bonus_world(bonus->y), (spin & 2047u) * angle_unit, scale};
    return true;
}

unsigned ax_game_background(struct AxGame *game, unsigned elapsed, enum AxMineMotion mines,
                            struct AxCraftPose craft, bool finale)
{
    game->bonus_landed = game->bonus_crushed = 0;
    move_enemies(game, elapsed, false, mines);
    advance_field_heights(game, elapsed);
    return update_bonuses(game, elapsed, craft, finale);
}

unsigned ax_game_step(struct AxGame *game, enum AxDirection direction, unsigned elapsed)
{
    game->bonus_landed = game->bonus_crushed = 0;
    if (game->ended)
        return AX_EVENT_NONE;
    if (elapsed >= game->time_left) {
        game->time_left = 0;
        return lose_life(game, 0, 0);
    }
    game->time_left -= elapsed;
    game->score_tick += elapsed;
    while (game->score_tick >= 1000) {
        game->score_tick -= 1000;
        game->score -= game->score < 50 ? game->score : 50;
    }

    unsigned events = 0;
    game->motion += elapsed * game->player_speed;
    while (game->motion >= 1.0f) {
        game->motion -= 1.0f;
        events |= move_player(game, direction);
        if (events & (AX_EVENT_LEVEL_CLEAR | AX_EVENT_LOST_LIFE))
            return events;
    }
    events |= move_enemies(game, elapsed, true, AX_MINES_ROLL);
    if (events & AX_EVENT_LOST_LIFE)
        return events;
    if (advance_burn(game, elapsed))
        return events | lose_trail(game);
    float follow = (float)elapsed / (24.0f + elapsed);
    game->craft_x += (craft_world(game->player_x) - game->craft_x) * follow;
    game->craft_z += (craft_world(game->player_y) - game->craft_z) * follow;
    advance_field_heights(game, elapsed);
    unsigned bonuses = update_bonuses(game, elapsed,
        (struct AxCraftPose){game->craft_x, game->craft_height, game->craft_z}, false);
    /* Original craft lift over a cut and slower descent after reconnecting. */
    if (game->cutting)
        game->craft_height = fminf(0.014f, game->craft_height + elapsed * 0.00002f);
    else
        game->craft_height = fmaxf(0.008f, game->craft_height - elapsed * 0.000007f);
    return events | bonuses;
}
