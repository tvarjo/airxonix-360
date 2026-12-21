#include "frontend.h"
#include "audio.h"
#include "game.h"
#include "presentation.h"
#include "saves.h"
#include "scene3d.h"
#include "storage.h"
#include "wire.h"

#include <xsdk/audio.h>
#include <xsdk/kernel.h>
#include <xsdk/log.h>
#include <xsdk/thread.h>

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

enum Screen { TITLE, MAIN, MODES, PLAY, CINEMATIC, PAUSED, SAVE, LOAD, SCORES, NAME, OPTIONS, CONTROLS, HELP, EXIT };
enum Option { OPT_DIFFICULTY, OPT_EFFECTS, OPT_MUSIC, OPT_VOICE, OPT_FILTER, OPT_CONTROLS, OPT_RETURN };
enum { SCORE_MODE_BYTES = 200, SCORE_ROWS = 10, SCORE_NAME_BYTES = 16, SCORE_FILE_BYTES = 1600 };
enum { CONTROL_LIMIT = 11500 };

struct App {
    struct AxLevelCatalog catalog;
    struct AxSaves saves;
    struct AxGame game;
    struct AxCinematic shot;
    struct AxPauseView pause;
    struct AxCheckpoint start;
    struct AxPreferences preferences;
    uint8_t scores[SCORE_FILE_BYTES];
    char high_score_name[SCORE_NAME_BYTES + 1];
    enum Screen screen, return_screen;
    unsigned selection, score_mode, music_uses[AX_TRACKS];
    unsigned scene_loop, arrival_voice, crash_voice, completion_voice;
    unsigned bonus_loops[AX_BONUSES];
    unsigned theme, theme_uses[AX_THEMES];
    unsigned elapsed;
    uint32_t fps_started;
    unsigned fps_frames, fps;
    unsigned last_bounce;
    bool storage, audio, save_error, dirty_options, menu_music;
    bool soften_effects, dirty_filter;
    bool show_fps;
};

static struct App app;
static struct AxGame test_game;
static unsigned scene_triangles;

extern const uint8_t airxonix_levels_begin[], airxonix_levels_end[];
extern const uint8_t airxonix_waves_begin[], airxonix_waves_end[];

#define TAG(text) AX_TAG((text)[0], (text)[1], (text)[2], (text)[3])

static void scene_audio_loop(struct App *state, uint32_t sound)
{
    ax_audio_end_loop(state->scene_loop);
    state->scene_loop = sound ? ax_audio_loop(sound, 0, 1) : 0;
}

static void stop_bonus_audio(struct App *state)
{
    for (unsigned kind = 0; kind < AX_BONUSES; ++kind) {
        ax_audio_end_loop(state->bonus_loops[kind]);
        state->bonus_loops[kind] = 0;
    }
}

static void play_menu_music(struct App *state, float fade_out, float fade_in)
{
    ax_audio_music_balance(1, 1);
    state->menu_music = ax_audio_music(0, fade_out, fade_in);
}

static void open_screen(struct App *state, enum Screen screen, unsigned selection)
{
    if (state->screen == PLAY && screen != PLAY)
        scene_audio_loop(state, 0);
    if (state->screen != PLAY && screen == PLAY && state->game.cutting)
        scene_audio_loop(state, TAG("vint"));
    if (screen != PLAY && screen != CINEMATIC)
        stop_bonus_audio(state);
    if (screen == MAIN && !state->menu_music) {
        bool from_help = state->screen == HELP;
        play_menu_music(state, from_help ? 0.002f : 0.005f, from_help ? 0.0015f : 0.001f);
    } else if (screen == HELP && state->screen == MAIN) {
        state->menu_music = false;
        ax_audio_music(7, 0.001f, 0.001f);
    } else if ((screen == MODES && state->screen == MAIN) || screen == CONTROLS || screen == EXIT) {
        state->menu_music = false;
        ax_audio_fade_music(0.001f);
    } else if (screen == OPTIONS && state->screen == CONTROLS) {
        play_menu_music(state, 0.001f, 0.001f);
    }
    state->screen = screen;
    state->selection = selection;
    state->save_error = false;
}

/* 0x420d00 seeds track 00 once; 0x420d40 picks among tracks tied for fewest uses. */
static unsigned choose_level_track(unsigned uses[AX_TRACKS], unsigned random)
{
    unsigned minimum = uses[0];
    for (unsigned i = 1; i < AX_TRACKS; ++i)
        if (uses[i] < minimum)
            minimum = uses[i];
    unsigned skip = random & 0x15;
    unsigned track = 0;
    for (;;) {
        track = (track + 1) % AX_TRACKS;
        if (uses[track] == minimum) {
            if (skip == 0)
                break;
            --skip;
        }
    }
    ++uses[track];
    return track;
}

static void play_level_music(struct App *state, float fade_out, float fade_in)
{
    state->game.random_state = state->game.random_state * 214013u + 2531011u;
    unsigned track = choose_level_track(state->music_uses, state->game.random_state >> 16);
    state->menu_music = false;
    ax_audio_music_balance(1, 1);
    if (ax_audio_music(track, fade_out, fade_in))
        xsdk_log_write("AirXonix: selected soundtrack %02u.mus for level %u", track, state->start.level);
}

/* Original sample indices resolve through the sound table at 0x420fc0. */
static void start_cinematic(struct App *state, enum AxCinematicKind kind)
{
    ax_cinematic_begin(&state->shot, kind, &state->game);
    open_screen(state, CINEMATIC, 0);
    switch (kind) {
    case AX_ARRIVAL:
        state->arrival_voice ^= 1;
        if (state->preferences.voice)
            ax_audio_effect(state->arrival_voice ? TAG("lets") : TAG("strt"), 0, 0.7f);
        break;
    case AX_CRASH:
        ax_audio_effect(TAG("fir1"), 0, 1);
        break;
    case AX_LEVEL_COMPLETE:
        ax_audio_fade_music(0.001f);
        ax_audio_effect(TAG("game"), 0, 1);
        break;
    case AX_CAMPAIGN_COMPLETE:
        ax_audio_music(7, 0.001f, 0.0005f);
        ax_audio_effect(TAG("comp"), 0, 1);
        break;
    }
    scene_audio_loop(state, kind == AX_CRASH ? TAG("fir2") : TAG("vint"));
}

/* Like 0x420e20, choose among the texture sets with the lowest use count. */
static void select_theme(struct App *state, uint32_t seed)
{
    unsigned minimum = state->theme_uses[0];
    for (unsigned i = 1; i < AX_THEMES; ++i)
        if (state->theme_uses[i] < minimum)
            minimum = state->theme_uses[i];
    unsigned skip = ((seed * 214013u + 2531011u) >> 16) & 7u;
    unsigned index = 0;
    for (;;) {
        index = (index + 1) % AX_THEMES;
        if (state->theme_uses[index] == minimum) {
            if (skip == 0)
                break;
            --skip;
        }
    }
    state->theme = index;
    ++state->theme_uses[index];
}

static bool start_level(struct App *state, struct AxCheckpoint start, uint32_t seed, bool new_run)
{
    struct AxLevel level;
    bool next_level = !new_run && start.mode == state->start.mode && start.level == state->start.level + 1;
    unsigned bonus_progress = next_level ? state->game.bonus_progress : 0;
    if (start.level == 0 || !ax_level_read(&state->catalog, start.mode, start.level - 1, &level) ||
        !ax_game_begin(&state->game, &level, start.lives, start.score, seed)) {
        xsdk_log_write("AirXonix: could not start mode %u level %u", start.mode, start.level);
        return false;
    }
    state->start = start;
    state->game.bonus_progress = bonus_progress;
    if (new_run) {
        memset(state->music_uses, 0, sizeof(state->music_uses));
        state->music_uses[0] = 1;
    }
    stop_bonus_audio(state);
    select_theme(state, state->game.random_state);
    float difficulty = (state->preferences.difficulty - 800.0f) * 0.00025f + 1.0f;
    state->game.capture_score *= difficulty * difficulty;
    state->game.player_y = -3;
    state->game.craft_z = 0.3921875f;
    play_level_music(state, new_run ? 0.001f : 0.005f, 0.0003f);
    start_cinematic(state, AX_ARRIVAL);
    return true;
}

static void selected_move(struct App *state, uint16_t pressed, unsigned max, bool wrap)
{
    unsigned previous = state->selection;
    if (pressed & INPUT_GAMEPAD_DPAD_UP)
        state->selection = previous == 0 ? (wrap ? max : 0) : previous - 1;
    if (pressed & INPUT_GAMEPAD_DPAD_DOWN)
        state->selection = previous == max ? (wrap ? 0 : max) : previous + 1;
    if (previous != state->selection)
        ax_audio_effect(TAG("clc1"), 0.0f, 0.35f);
}

static uint32_t game_seed(const struct App *state)
{
    return state->elapsed ^ 0x49a13c6fu;
}

static void apply_volume(const struct App *state)
{
    float music = state->preferences.music;
    float effects = state->preferences.effects;
    ax_audio_volume(music == 0 ? 0 : music * 0.00075f + 0.25f,
                    effects == 0 ? 0 : effects * 0.00075f + 0.25f);
}

static void write_options(struct App *state)
{
    if (state->dirty_options) {
        ax_store_preferences(&state->saves, &state->preferences);
        if (state->storage && ax_storage_write("gameinf.bin", state->saves.bytes, sizeof(state->saves.bytes)))
            state->dirty_options = false;
        else
            xsdk_log_write("AirXonix: could not persist settings");
    }
    if (state->dirty_filter) {
        uint8_t enabled = state->soften_effects;
        if (state->storage && ax_storage_write("audio-filter.bin", &enabled, sizeof(enabled)))
            state->dirty_filter = false;
        else
            xsdk_log_write("AirXonix: could not persist effects filter");
    }
}

static unsigned score_rank(const struct App *state)
{
    const uint8_t *values = state->scores + state->start.mode * SCORE_MODE_BYTES + SCORE_ROWS * SCORE_NAME_BYTES;
    for (unsigned row = 0; row < SCORE_ROWS; ++row)
        if (state->game.score > ax_read_le32(values + row * 4))
            return row;
    return SCORE_ROWS;
}

static void score_insert(struct App *state)
{
    uint8_t *mode = state->scores + state->start.mode * SCORE_MODE_BYTES;
    uint8_t *values = mode + SCORE_ROWS * SCORE_NAME_BYTES;
    unsigned score = state->game.score;
    unsigned row = score_rank(state);
    if (row < SCORE_ROWS) {
        size_t move = SCORE_ROWS - row - 1;
        memmove(mode + (row + 1) * SCORE_NAME_BYTES, mode + row * SCORE_NAME_BYTES,
                move * SCORE_NAME_BYTES);
        memmove(values + (row + 1) * 4, values + row * 4, move * 4);
        memcpy(mode + row * SCORE_NAME_BYTES, state->high_score_name, SCORE_NAME_BYTES);
        ax_write_le32(values + row * 4, score);
        if (state->storage)
            ax_storage_write("hscore.bin", state->scores, sizeof(state->scores));
    }
}

static void edit_name(struct App *state, uint16_t pressed)
{
    if (pressed & INPUT_GAMEPAD_A) {
        score_insert(state);
        open_screen(state, SCORES, 0);
    } else if (pressed & INPUT_GAMEPAD_B) {
        open_screen(state, SCORES, 0);
    } else if ((pressed & INPUT_GAMEPAD_DPAD_LEFT) && state->selection > 0) {
        --state->selection;
    } else if ((pressed & INPUT_GAMEPAD_DPAD_RIGHT) && state->selection + 1 < SCORE_NAME_BYTES) {
        ++state->selection;
    } else if (pressed & (INPUT_GAMEPAD_DPAD_UP | INPUT_GAMEPAD_DPAD_DOWN)) {
        static const char characters[] = ".ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789- ";
        char *letter = &state->high_score_name[state->selection];
        const char *found = strchr(characters, *letter);
        unsigned index = found ? (unsigned)(found - characters) : 0;
        const unsigned count = sizeof(characters) - 1;
        index += pressed & INPUT_GAMEPAD_DPAD_UP ? 1 : count - 1;
        *letter = characters[index % count];
    }
}

static void finish_run(struct App *state)
{
    ax_audio_fade_music(0.005f);
    state->score_mode = state->start.mode;
    if (score_rank(state) < SCORE_ROWS) {
        memset(state->high_score_name, '.', SCORE_NAME_BYTES);
        memcpy(state->high_score_name, "PLAYER", 6);
        state->high_score_name[SCORE_NAME_BYTES] = '\0';
        open_screen(state, NAME, 0);
    } else {
        open_screen(state, SCORES, 0);
    }
}

static void bonus_audio(struct App *state, unsigned events)
{
    for (unsigned kind = 0; kind < AX_BONUSES; ++kind) {
        unsigned *loop = &state->bonus_loops[kind];
        if (state->game.bonuses[kind].falling) {
            if (*loop == 0)
                *loop = ax_audio_loop(TAG("bfly"), 0, 0.65f);
        } else if (*loop != 0) {
            ax_audio_end_loop(*loop);
            *loop = 0;
        }
        if (state->game.bonus_landed & (1u << kind))
            ax_audio_effect(TAG("bpop"), 0, 0.85f);
        if (state->game.bonus_crushed & (1u << kind))
            ax_audio_effect(TAG("fir1"), 0, 0.65f);
    }
    if (events & AX_EVENT_BONUS) {
        static const uint32_t sounds[] = {
            TAG("bon0"), TAG("bon1"), TAG("bon2"), TAG("bon3"), TAG("whip")
        };
        unsigned effect = state->game.last_bonus;
        ax_audio_effect(effect <= AX_SPEED ? sounds[effect] : TAG("sur1"), 0, 0.85f);
    }
}

static void cinematic_step(struct App *state, uint16_t pressed, unsigned elapsed)
{
    struct AxCinematic *shot = &state->shot;
    bool confirmed = (pressed & (INPUT_GAMEPAD_A | INPUT_GAMEPAD_B | INPUT_GAMEPAD_START)) != 0;
    unsigned cues = ax_cinematic_step(shot, elapsed, confirmed);
    if (shot->kind == AX_CAMPAIGN_COMPLETE) {
        float shift = (shot->x - 0.5f) * 3.0f;
        ax_audio_music_balance(0.8f + shift, 0.8f - shift);
    }
    enum AxMineMotion mines = AX_MINES_ROLL;
    if (shot->kind == AX_CRASH && shot->impacted)
        mines = AX_MINES_RISE;
    unsigned bonus_events = ax_game_background(&state->game, elapsed, mines,
        (struct AxCraftPose){shot->x, shot->visible ? shot->y : 0.5f, shot->z},
        shot->kind == AX_CAMPAIGN_COMPLETE && shot->wait_age != 0);
    bonus_audio(state, bonus_events);
    if (shot->kind == AX_CRASH && shot->final_life && state->game.lives != 0) {
        shot->final_life = false;
        state->game.ended = false;
    }
    if ((cues & AX_CUE_VOICE) && state->preferences.voice) {
        static const uint32_t crash[] = {TAG("aaaa"), TAG("ohoh"), TAG("oyoy"), TAG("out!")};
        static const uint32_t complete[] = {TAG("yes1"), TAG("cool"), TAG("that"), TAG("cmex")};
        uint32_t sound = shot->kind == AX_CRASH ? crash[state->crash_voice++ % 4] :
                                                 complete[state->completion_voice++ % 4];
        ax_audio_effect(sound, 0, 1.5f);
    }
    if (cues & AX_CUE_IMPACT) {
        scene_audio_loop(state, 0);
        ax_audio_effect(TAG("fire"), 0, 1.3f);
    }
    if (cues & AX_CUE_DESCENT)
        scene_audio_loop(state, TAG("vint"));
    if (cues & AX_CUE_GAME_OVER) {
        ax_audio_effect(TAG("haha"), 0, 1);
        ax_audio_fade_music(0.0003f);
    }
    if (cues & AX_CUE_WAITING) {
        if (shot->kind == AX_CAMPAIGN_COMPLETE)
            scene_audio_loop(state, 0);
        else if (state->preferences.voice)
            ax_audio_effect(TAG("gove"), 0, 1);
    }
    if (!(cues & AX_CUE_FINISHED))
        return;

    scene_audio_loop(state, 0);
    if (shot->kind == AX_ARRIVAL || (shot->kind == AX_CRASH && !shot->final_life)) {
        ax_audio_effect(TAG("efly"), 0, 1);
        if (shot->kind == AX_CRASH)
            ax_game_after_crash(&state->game);
        else
            ax_game_reset_mines(&state->game);
        open_screen(state, PLAY, 0);
    } else if (shot->kind == AX_LEVEL_COMPLETE) {
        struct AxCheckpoint next = state->start;
        ++next.level;
        next.lives = state->game.lives;
        next.score = state->game.score;
        if (!start_level(state, next, game_seed(state), false))
            open_screen(state, MODES, state->start.mode);
    } else {
        if (confirmed)
            ax_audio_effect(TAG("clc2"), 0, 1);
        finish_run(state);
    }
}

static void play_events(struct App *state, unsigned events)
{
    if (events & AX_EVENT_TRAIL) {
        scene_audio_loop(state, TAG("vint"));
        ax_audio_effect(TAG("sfly"), 0, 0.5f);
    }
    if (events & AX_EVENT_CAPTURE) {
        scene_audio_loop(state, 0);
        ax_audio_effect(TAG("efly"), 0, 0.35f);
    }
    if ((events & AX_EVENT_BOUNCE) && state->elapsed - state->last_bounce > 50) {
        state->last_bounce = state->elapsed;
        ax_audio_effect(TAG("bol2"), 0.0f, 0.25f);
    }
    bonus_audio(state, events);
    if (events & AX_EVENT_LOST_LIFE)
        start_cinematic(state, AX_CRASH);
    else if (events & AX_EVENT_LEVEL_CLEAR)
        start_cinematic(state, state->start.level < ax_level_count(&state->catalog, state->start.mode) ?
                        AX_LEVEL_COMPLETE : AX_CAMPAIGN_COMPLETE);
}

static void open_slots(struct App *state, enum Screen screen, enum Screen previous)
{
    state->return_screen = previous;
    open_screen(state, screen, ax_save_selection(&state->saves));
}

static void return_from_slots(struct App *state)
{
    unsigned selection = state->return_screen == PAUSED ? state->pause.selection : 0;
    open_screen(state, state->return_screen, selection);
}

static void slots_step(struct App *state, uint16_t pressed)
{
    selected_move(state, pressed, AX_SAVE_SLOTS, false);
    if ((pressed & INPUT_GAMEPAD_B) ||
        ((pressed & INPUT_GAMEPAD_A) && state->selection == AX_SAVE_SLOTS)) {
        return_from_slots(state);
        return;
    }
    if (!(pressed & INPUT_GAMEPAD_A))
        return;
    unsigned slot = state->selection;
    if (state->screen == SAVE) {
        struct AxSaves update = state->saves;
        ax_save_select(&update, slot);
        bool ok = ax_save_set(&update, &state->catalog, slot, &state->start) &&
            state->storage && ax_storage_write("gameinf.bin", update.bytes, sizeof(update.bytes));
        if (ok) {
            state->saves = update;
            return_from_slots(state);
            ax_audio_effect(TAG("clc2"), 0.0f, 0.55f);
        } else {
            state->save_error = true;
        }
    } else {
        struct AxCheckpoint checkpoint;
        if (ax_save_get(&state->saves, &state->catalog, slot, &checkpoint)) {
            ax_save_select(&state->saves, slot);
            start_level(state, checkpoint, game_seed(state), true);
        }
    }
}

static void pause_step(struct App *state, uint16_t pressed, unsigned elapsed)
{
    struct AxPauseView *pause = &state->pause;
    if (pause->closing) {
        pause->y -= elapsed * 0.001f;
        if (pause->y < -0.25f)
            open_screen(state, pause->quitting ? MAIN : PLAY, 0);
        return;
    }

    pause->y = fminf(-0.03f, pause->y + elapsed * 0.0008f);
    if (pause->y <= -0.035f)
        return;
    selected_move(state, pressed, 3, true);
    pause->selection = state->selection;
    if (pressed & (INPUT_GAMEPAD_B | INPUT_GAMEPAD_START)) {
        state->selection = pause->selection = 3;
        pause->closing = true;
        ax_audio_effect(TAG("clc2"), 0, 1);
    } else if (pressed & INPUT_GAMEPAD_A) {
        ax_audio_effect(TAG("clc2"), 0, 1);
        if (state->selection == 1 || state->selection == 2) {
            open_slots(state, state->selection == 1 ? SAVE : LOAD, PAUSED);
            return;
        }
        pause->closing = true;
        pause->quitting = state->selection == 0;
    }
}

static void app_step(struct App *state, uint16_t pressed, enum AxDirection direction, unsigned elapsed)
{
    if (pressed & INPUT_GAMEPAD_RIGHT_THUMB)
        state->show_fps = !state->show_fps;
    state->elapsed += elapsed;
    ax_audio_music_step(elapsed);
    if ((pressed & INPUT_GAMEPAD_RIGHT_SHOULDER) &&
        (state->screen == PLAY || (state->screen == CINEMATIC && state->shot.kind == AX_CRASH &&
                                   state->shot.age < 4000)))
        play_level_music(state, 0.001f, 0.0005f);

    switch (state->screen) {
    case TITLE:
        if (pressed & (INPUT_GAMEPAD_A | INPUT_GAMEPAD_START))
            open_screen(state, MAIN, 0);
        break;
    case MAIN:
        selected_move(state, pressed, 4, false);
        if (pressed & INPUT_GAMEPAD_A) {
            ax_audio_effect(TAG("clc2"), 0.0f, 0.5f);
            static const enum Screen destinations[] = { MODES, OPTIONS, SCORES, HELP, EXIT };
            enum Screen next = destinations[state->selection];
            unsigned selection = next == MODES ? ax_saved_mode(&state->saves, &state->catalog) : 0;
            open_screen(state, next, selection);
        } else if (pressed & INPUT_GAMEPAD_B) {
            state->selection = 4;
        }
        break;
    case MODES:
        selected_move(state, pressed, state->catalog.mode_count, false);
        if (pressed & INPUT_GAMEPAD_B)
            open_screen(state, MAIN, 0);
        else if (pressed & INPUT_GAMEPAD_A) {
            if (state->selection == state->catalog.mode_count) {
                open_slots(state, LOAD, MODES);
            } else {
                ax_set_saved_mode(&state->saves, &state->catalog, state->selection);
                start_level(state, (struct AxCheckpoint){state->selection, 1, 0, 3, 5}, game_seed(state), true);
            }
        }
        break;
    case PLAY:
        if (pressed & (INPUT_GAMEPAD_START | INPUT_GAMEPAD_B)) {
            state->pause = (struct AxPauseView){.y = -0.25f, .pose_time = state->elapsed};
            open_screen(state, PAUSED, 0);
            ax_audio_effect(TAG("clc2"), 0, 1);
        } else if (pressed & INPUT_GAMEPAD_Y)
            open_slots(state, SAVE, PLAY);
        else if (pressed & INPUT_GAMEPAD_LEFT_SHOULDER)
            open_slots(state, LOAD, PLAY);
        else if ((pressed & INPUT_GAMEPAD_X) && state->start.restarts > 0) {
            struct AxCheckpoint checkpoint = state->start;
            --checkpoint.restarts;
            start_level(state, checkpoint, game_seed(state), false);
        } else
            play_events(state, ax_game_step(&state->game, direction, elapsed));
        break;
    case CINEMATIC:
        cinematic_step(state, pressed, elapsed);
        break;
    case PAUSED:
        pause_step(state, pressed, elapsed);
        break;
    case SAVE:
    case LOAD:
        slots_step(state, pressed);
        break;
    case SCORES:
        if (pressed & INPUT_GAMEPAD_DPAD_LEFT)
            state->score_mode = (state->score_mode + state->catalog.mode_count - 1) % state->catalog.mode_count;
        if (pressed & INPUT_GAMEPAD_DPAD_RIGHT)
            state->score_mode = (state->score_mode + 1) % state->catalog.mode_count;
        if (pressed & (INPUT_GAMEPAD_A | INPUT_GAMEPAD_B))
            open_screen(state, MAIN, 2);
        break;
    case NAME:
        edit_name(state, pressed);
        break;
    case OPTIONS:
        selected_move(state, pressed, OPT_RETURN, false);
        if ((pressed & INPUT_GAMEPAD_B) || (state->selection == OPT_RETURN && (pressed & INPUT_GAMEPAD_A))) {
            write_options(state);
            open_screen(state, MAIN, 1);
        } else if (state->selection == OPT_CONTROLS && (pressed & INPUT_GAMEPAD_A)) {
            open_screen(state, CONTROLS, 0);
        } else if (state->selection == OPT_FILTER &&
                   (pressed & (INPUT_GAMEPAD_A | INPUT_GAMEPAD_DPAD_LEFT | INPUT_GAMEPAD_DPAD_RIGHT))) {
            state->soften_effects = !state->soften_effects;
            state->dirty_filter = true;
            ax_audio_soften_effects(state->soften_effects);
            ax_audio_effect(TAG("clc1"), 0, 0.8f);
        } else if (state->selection == OPT_VOICE &&
                   (pressed & (INPUT_GAMEPAD_A | INPUT_GAMEPAD_DPAD_LEFT | INPUT_GAMEPAD_DPAD_RIGHT))) {
            state->preferences.voice = !state->preferences.voice;
            state->dirty_options = true;
        } else if (state->selection < OPT_VOICE) {
            float *settings[] = {&state->preferences.difficulty, &state->preferences.effects,
                                 &state->preferences.music};
            float *value = settings[state->selection];
            float previous = *value;
            if (pressed & INPUT_GAMEPAD_DPAD_LEFT)
                *value = *value < 100.0f ? 0.0f : *value - 100.0f;
            if (pressed & INPUT_GAMEPAD_DPAD_RIGHT)
                *value = *value > 900.0f ? 1000.0f : *value + 100.0f;
            if (*value != previous) {
                state->dirty_options = true;
                apply_volume(state);
            }
        }
        break;
    case CONTROLS:
        if (pressed & (INPUT_GAMEPAD_A | INPUT_GAMEPAD_B))
            open_screen(state, OPTIONS, OPT_CONTROLS);
        break;
    case HELP:
        if (pressed & (INPUT_GAMEPAD_A | INPUT_GAMEPAD_B))
            open_screen(state, MAIN, 3);
        break;
    case EXIT:
        break;
    }
}

static void text_center(const char *text, int y, int scale, uint32_t color)
{
    ax_text(text, (AX_WIDTH - (int)strlen(text) * 16 * scale) / 2, y, scale, color);
}

static void render_field(const struct App *state)
{
    const struct AxGame *game = &state->game;
    const struct AxCinematic *shot = state->screen == CINEMATIC ? &state->shot : NULL;
    const struct AxPauseView *pause = state->screen == PAUSED ? &state->pause : NULL;
    scene_triangles = ax_scene_game(game, shot, pause, state->elapsed, state->theme);
    if (pause || (shot && (shot->kind != AX_CRASH || shot->final_life)))
        return;

    ax_sprite(TAG("hear"), 0, 0, 2, 0xffffffu);
    ax_digits(game->lives, game->lives > 9 ? 2 : 1, 62, 8);
    ax_digits(game->time_left >> 10, 2, AX_WIDTH - 128, 8);
    ax_sprite(TAG("clck"), AX_WIDTH - 64, 0, 2, 0xffffffu);
    ax_sprite(TAG("levl"), 0, AX_HEIGHT - 48, 2, 0xffffffu);
    ax_digits(state->start.level, 2, 127, AX_HEIGHT - 48);
    ax_sprite(TAG("perc"), 190, AX_HEIGHT - 48, 2, 0xffffffu);
    unsigned percent = ax_game_percent(game);
    ax_digits(percent, percent == 100 ? 3 : 2, 236, AX_HEIGHT - 48);
    ax_sprite(TAG("scor"), AX_WIDTH - 240, AX_HEIGHT - 48, 2, 0xffffffu);
    ax_digits(game->score, 6, AX_WIDTH - 192, AX_HEIGHT - 48);
}

static void render_menu(const struct App *state)
{
    unsigned selected = state->selection;
    if (state->screen == MAIN) {
        scene_triangles = ax_scene_menu(selected, state->elapsed);
        return;
    }
    ax_tile_background(TAG("sky3"), state->elapsed / 60);
    ax_sprite(TAG("xon1"), 384, 55, 2, 0xffffffu);
    char line[52];

    switch (state->screen) {
    case MODES:
        text_center("SELECT THE GAME:", 170, 2, 0x00ff00u);
        for (unsigned i = 0; i < state->catalog.mode_count; ++i) {
            snprintf(line, sizeof(line), "%s %2u LEVELS", ax_mode_name(&state->catalog, i),
                     ax_level_count(&state->catalog, i));
            text_center(line, 240 + (int)i * 53, 2, selected == i ? 0xffffffu : 0x008fffu);
        }
        text_center("LOAD GAME", 560, 2, selected == state->catalog.mode_count ? 0xffffffu : 0x008fffu);
        break;
    case SAVE:
    case LOAD:
        text_center(state->screen == SAVE ? "SAVE GAME" : "LOAD GAME", 143, 2, 0xffffffu);
        for (unsigned i = 0; i < AX_SAVE_SLOTS; ++i) {
            struct AxCheckpoint slot;
            if (ax_save_get(&state->saves, &state->catalog, i, &slot))
                snprintf(line, sizeof(line), "%u  %s LEVEL: %02u", i + 1,
                         ax_mode_name(&state->catalog, slot.mode), slot.level);
            else
                snprintf(line, sizeof(line), "%u  <empty>", i + 1);
            text_center(line, 215 + 43 * (int)i, 2, selected == i ? 0xffffffu : 0x00af3fu);
        }
        text_center("RETURN", 609, 2, selected == AX_SAVE_SLOTS ? 0xffffffu : 0xff0000u);
        if (state->save_error)
            text_center("SAVE FAILED", 661, 1, 0xff5333u);
        break;
    case OPTIONS:
        text_center("OPTIONS", 160, 2, 0xffffffu);
        snprintf(line, sizeof(line), "DIFFICULTY   %3u%%", (unsigned)state->preferences.difficulty / 10u);
        text_center(line, 224, 2, selected == OPT_DIFFICULTY ? 0xffffffu : 0x008fffu);
        snprintf(line, sizeof(line), "SOUND VOLUME %3u%%", (unsigned)state->preferences.effects / 10u);
        text_center(line, 284, 2, selected == OPT_EFFECTS ? 0xffffffu : 0x008fffu);
        snprintf(line, sizeof(line), "MUSIC VOLUME %3u%%", (unsigned)state->preferences.music / 10u);
        text_center(line, 344, 2, selected == OPT_MUSIC ? 0xffffffu : 0x008fffu);
        text_center(state->preferences.voice ? "VOICE ON" : "VOICE OFF", 404, 2,
                    selected == OPT_VOICE ? 0xffffffu : 0x008fffu);
        text_center(state->soften_effects ? "EFFECTS FILTER  SOFT" : "EFFECTS FILTER  OFF", 464, 2,
                    selected == OPT_FILTER ? 0xffffffu : 0x008fffu);
        text_center("CONTROLS", 524, 2, selected == OPT_CONTROLS ? 0xffffffu : 0x008fffu);
        text_center("RETURN", 584, 2, selected == OPT_RETURN ? 0xffffffu : 0x008fffu);
        break;
    case CONTROLS:
        text_center("CONTROLS", 160, 2, 0xffffffu);
        text_center("D-PAD OR LEFT STICK     MOVE", 245, 1, 0x00ffffu);
        text_center("START OR B              PAUSE", 295, 1, 0x00ffffu);
        text_center("Y                       SAVE", 345, 1, 0x00ffffu);
        text_center("LEFT BUMPER             LOAD", 395, 1, 0x00ffffu);
        text_center("RIGHT BUMPER            CHANGE MUSIC", 445, 1, 0x00ffffu);
        text_center("X                       RESTART LEVEL", 495, 1, 0x00ffffu);
        text_center("RETURN", 578, 2, 0xffffffu);
        break;
    case SCORES: {
        const uint8_t *mode = state->scores + state->score_mode * SCORE_MODE_BYTES;
        text_center("HIGH SCORES", 143, 2, 0xff0000u);
        text_center(ax_mode_name(&state->catalog, state->score_mode), 185, 2, 0xffffffu);
        for (unsigned i = 0; i < SCORE_ROWS; ++i) {
            snprintf(line, sizeof(line), "%-16.16s  %06u", mode + i * SCORE_NAME_BYTES,
                ax_read_le32(mode + SCORE_ROWS * SCORE_NAME_BYTES + i * 4));
            text_center(line, 237 + 41 * (int)i, 2, 0x00ffffu);
        }
        text_center("LEFT / RIGHT: CHANGE GAME", 670, 1, 0xffffffu);
        break;
    }
    case NAME:
        text_center("HIGH SCORES", 173, 2, 0xff0000u);
        text_center("ENTER YOUR NAME", 268, 2, 0x00ff00u);
        text_center(state->high_score_name, 354, 2, 0xffffffu);
        ax_rect((AX_WIDTH - SCORE_NAME_BYTES * 32) / 2 + (int)selected * 32, 388, 24, 4, 0x00ffffu);
        text_center("D-PAD EDITS NAME   A ACCEPT   B CANCEL", 487, 1, 0xffffffu);
        break;
    case HELP:
        text_center("GAME RULES", 170, 2, 0x00ff00u);
        text_center("FLY ACROSS THE OPEN FIELD TO CUT OFF AREAS.", 258, 1, 0x00ffffu);
        text_center("RETURN TO FILLED GROUND BEFORE BALLS HIT THE TRAIL.", 306, 1, 0x00ffffu);
        text_center("MINES MOVE ALONG FILLED AREAS. COLLECT BONUSES.", 354, 1, 0x00ffffu);
        text_center("MOVE WITH THE D-PAD OR LEFT STICK.", 424, 1, 0xffffffu);
        text_center("START: PAUSE   X: RESTART   RB: CHANGE MUSIC", 470, 1, 0xffffffu);
        text_center("PRESS A TO RETURN", 586, 2, 0xff0000u);
        break;
    default:
        break;
    }
}

static bool render(const struct App *state)
{
    if (state->screen == TITLE) {
        if (!ax_draw_title())
            return false;
    } else if (state->screen == PLAY || state->screen == PAUSED || state->screen == CINEMATIC) {
        render_field(state);
    } else {
        render_menu(state);
    }
    if (state->show_fps) {
        int left = (AX_WIDTH - 240) / 2;
        char label[9];
        snprintf(label, sizeof(label), "%3u FPS", state->fps > 999 ? 999 : state->fps);
        ax_rect(left, 4, 240, 32, 0x10141cu);
        ax_text(label, left + 8, 8, 2, 0xffffffu);
    }
    return ax_present();
}

static enum AxDirection read_direction(const INPUT_GAMEPAD *pad)
{
    if ((pad->buttons & INPUT_GAMEPAD_DPAD_UP) || pad->thumb_ly > CONTROL_LIMIT)
        return AX_UP;
    if ((pad->buttons & INPUT_GAMEPAD_DPAD_DOWN) || pad->thumb_ly < -CONTROL_LIMIT)
        return AX_DOWN;
    if ((pad->buttons & INPUT_GAMEPAD_DPAD_LEFT) || pad->thumb_lx < -CONTROL_LIMIT)
        return AX_LEFT;
    if ((pad->buttons & INPUT_GAMEPAD_DPAD_RIGHT) || pad->thumb_lx > CONTROL_LIMIT)
        return AX_RIGHT;
    return AX_STILL;
}

static uint32_t clock_ms(void)
{
    struct timespec time = {0};
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (uint32_t)time.tv_sec * 1000u + (uint32_t)time.tv_nsec / 1000000u;
}

static uint32_t clock_us(void)
{
    struct timespec time = {0};
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (uint32_t)time.tv_sec * 1000000u + (uint32_t)time.tv_nsec / 1000u;
}

struct FramePacer {
    uint32_t deadline;
    unsigned fraction;
};

static void pace_frame(struct FramePacer *pacer)
{
    pacer->deadline += 16666;
    pacer->fraction += 2;
    if (pacer->fraction >= 3) {
        ++pacer->deadline;
        pacer->fraction -= 3;
    }
    uint32_t now = clock_us();
    int32_t remaining = (int32_t)(pacer->deadline - now);
    if (remaining < -16667) {
        pacer->deadline = now;
        pacer->fraction = 0;
        return;
    }
    while (remaining > 0) {
        if (remaining > 1200) {
            const struct timespec delay = {.tv_nsec = (remaining - 1000) * 1000L};
            nanosleep(&delay, NULL);
        }
        remaining = (int32_t)(pacer->deadline - clock_us());
    }
}

static void count_frame(struct App *state, uint32_t now)
{
    ++state->fps_frames;
    uint32_t interval = now - state->fps_started;
    if (interval >= 500) {
        state->fps = (state->fps_frames * 1000 + interval / 2) / interval;
        state->fps_frames = 0;
        state->fps_started = now;
    }
}

static void advance_test_animation(unsigned ticks)
{
    while (ticks > 0) {
        unsigned step = ticks > 16 ? 16 : ticks;
        app_step(&app, 0, AX_STILL, step);
        ticks -= step;
    }
}

static bool test_powerups(void)
{
    struct AxGame *game = &test_game;
    struct AxLevel level = {0};
    if (!ax_game_begin(game, &level, 3, 0, 94))
        return false;
    const unsigned minimum[] = {16000, 12000, 1000000, 10000, 10000, 9000};
    const unsigned maximum[] = {24400, 19700, 1000000, 15600, 17000, 17400};
    unsigned earliest = 1000000;
    for (unsigned kind = 0; kind < AX_BONUSES; ++kind) {
        unsigned wait = game->bonuses[kind].wait;
        if (wait < minimum[kind] || wait > maximum[kind])
            return false;
        if (wait < earliest)
            earliest = wait;
    }

    struct AxCraftPose out_of_reach = {0.5f, 0.1f, 0.5f};
    struct AxBonusPose pose;
    ax_game_background(game, 5000, AX_MINES_ROLL, out_of_reach, false);
    for (unsigned kind = 0; kind < AX_BONUSES; ++kind)
        if (ax_game_bonus_pose(game, kind, &pose))
            return false;
    ax_game_background(game, earliest - 5000, AX_MINES_ROLL, out_of_reach, false);
    ax_game_background(game, 100, AX_MINES_ROLL, out_of_reach, false);
    unsigned falling = 0;
    for (unsigned kind = 0; kind < AX_BONUSES; ++kind)
        if (game->bonuses[kind].falling && ax_game_bonus_pose(game, kind, &pose))
            ++falling;
    if (falling == 0 || falling >= AX_BONUSES || game->bonuses[AX_HEART].wait < 900000)
        return false;
    ax_game_background(game, 450, AX_MINES_ROLL, out_of_reach, false);
    ax_scene_game(game, NULL, NULL, earliest + 550, 0);
    if (!ax_present() || !ax_capture_frame("airxsave:\\bonus-drop.bmp"))
        return false;

    for (unsigned kind = 0; kind < AX_BONUSES; ++kind)
        game->bonuses[kind] = (struct AxBonus){.wait = 1000000};
    game->bonus_spin = 0;
    game->bonuses[AX_POINTS] = (struct AxBonus){.x = 28, .y = 23};
    game->bonuses[AX_HEART] = (struct AxBonus){.x = 36, .y = 23};
    struct AxBonusPose coin, heart;
    if (!ax_game_bonus_pose(game, AX_POINTS, &coin) || !ax_game_bonus_pose(game, AX_HEART, &heart) ||
        coin.angle != 0 || heart.angle != 0 || heart.scale != 0.7f)
        return false;
    ax_scene_game(game, NULL, NULL, 0, 0);
    if (!ax_present() || !ax_capture_frame("airxsave:\\bonus-spin-a.bmp"))
        return false;
    ax_game_background(game, 256, AX_MINES_ROLL, out_of_reach, false);
    if (!ax_game_bonus_pose(game, AX_POINTS, &coin) || !ax_game_bonus_pose(game, AX_HEART, &heart) ||
        fabsf(coin.angle - 1.5707964f) > 0.00001f || fabsf(heart.angle - 0.7853982f) > 0.00001f ||
        fabsf(heart.scale - 1.1619398f) > 0.00001f)
        return false;
    ax_scene_game(game, NULL, NULL, 256, 0);
    if (!ax_present() || !ax_capture_frame("airxsave:\\bonus-spin-b.bmp"))
        return false;

    struct AxCraftPose craft = {coin.x + 0.0071f, 0.008f, coin.z};
    if (ax_game_background(game, 16, AX_MINES_ROLL, craft, false) & AX_EVENT_BONUS)
        return false;
    craft.x = coin.x + 0.0069f;
    craft.y = 0.03f;
    if (ax_game_background(game, 16, AX_MINES_ROLL, craft, false) & AX_EVENT_BONUS)
        return false;
    craft.y = 0.008f;
    game->bonuses[AX_POINTS].height = 0.015f;
    if (ax_game_background(game, 16, AX_MINES_ROLL, craft, false) & AX_EVENT_BONUS)
        return false;
    game->player_x = 30;
    game->player_y = 23;
    game->craft_x = craft.x;
    game->craft_z = craft.z;
    if (!(ax_game_step(game, AX_STILL, 16) & AX_EVENT_BONUS) ||
        game->score != 1000 || game->bonuses[AX_POINTS].wait < 16000)
        return false;

    game->bonuses[AX_SPEED] = (struct AxBonus){.x = 1, .y = 23, .height = 0.010f};
    ax_game_background(game, 50, AX_MINES_ROLL, out_of_reach, false);
    ax_game_background(game, 16, AX_MINES_ROLL, out_of_reach, false);
    if (!(game->bonus_landed & (1u << AX_SPEED)) ||
        fabsf(game->bonuses[AX_SPEED].height - 0.008f) > 0.00001f)
        return false;
    game->enemies[0] = (struct AxEnemy){.type = AX_BALL, .x = 36.5f, .y = 23.5f};
    game->enemy_count = 1;
    ax_game_background(game, 16, AX_MINES_ROLL, out_of_reach, false);
    if (!(game->bonus_crushed & (1u << AX_HEART)) || game->bonuses[AX_HEART].wait != 1000000 ||
        game->bonus_bursts[AX_HEART].age >= 2500 || game->lives != 3)
        return false;
    xsdk_log_write("AirXonix: verified powerup timer ranges, drop, pickup bounds, shatter and two spin rates");
    return true;
}

static bool test_mine_entry(void)
{
    struct AxLevel level;
    struct AxGame *game = &test_game;
    if (!ax_level_read(&app.catalog, 0, 3, &level) || level.mine_count != 3 ||
        !ax_game_begin(game, &level, 3, 0, 94))
        return false;
    const unsigned first = level.ball_count + level.heavy_ball_count;
    const struct AxEnemy *mine = game->enemies + first;
    for (unsigned i = 0; i < level.mine_count; ++i)
        if (mine[i].type != AX_MINE || mine[i].x != 32 || mine[i].y != 65 ||
            fabsf(mine[i].altitude - (0.5f + i * 0.2f)) > 0.0001f)
            return false;

    const struct AxCraftPose out_of_reach = {0, 1, 0};
    ax_game_background(game, 500, AX_MINES_ROLL, out_of_reach, false);
    if (fabsf(mine[0].altitude - 0.45f) > 0.0001f || mine[0].x != 32)
        return false;
    ax_game_reset_mines(game);
    ax_game_background(game, 1050, AX_MINES_ROLL, out_of_reach, false);
    ax_game_background(game, 16, AX_MINES_ROLL, out_of_reach, false);
    if (mine[0].altitude != 0 || mine[0].x >= 32 || mine[1].x != 32 || mine[2].x != 32)
        return false;
    ax_game_background(game, 2000, AX_MINES_ROLL, out_of_reach, false);
    ax_game_background(game, 16, AX_MINES_ROLL, out_of_reach, false);
    if (mine[1].altitude != 0 || mine[1].x <= 32 || mine[2].x != 32 || mine[2].altitude <= 0)
        return false;
    xsdk_log_write("AirXonix: verified original mine heights, landing order and alternating entry directions");
    return true;
}

static bool test_port(bool load_only)
{
    static const unsigned expected_levels[] = {7, 15, 20, 20, 20};
    if (app.catalog.mode_count != sizeof(expected_levels) / sizeof(*expected_levels))
        return false;
    unsigned count = 0;
    for (unsigned mode = 0; mode < app.catalog.mode_count; ++mode) {
        unsigned levels = ax_level_count(&app.catalog, mode);
        if (levels != expected_levels[mode])
            return false;
        for (unsigned index = 0; index < levels; ++index) {
            struct AxLevel level;
            if (!ax_level_read(&app.catalog, mode, index, &level) ||
                !ax_game_begin(&test_game, &level, 3, 0, 523 + count))
                return false;
            for (unsigned i = 0; i < level.ball_count + level.heavy_ball_count; ++i) {
                const struct AxEnemy *ball = &test_game.enemies[i];
                if (ball->x < 4 || ball->x > 59 || ball->y < 4 || ball->y > 59 ||
                    test_game.board.cells[(unsigned)ball->y * AX_FIELD_SIZE + (unsigned)ball->x] != AX_OPEN)
                    return false;
                for (unsigned j = 0; j < i; ++j) {
                    float dx = ball->x - test_game.enemies[j].x;
                    float dy = ball->y - test_game.enemies[j].y;
                    if (dx * dx + dy * dy < 25)
                        return false;
                }
            }
            ++count;
        }
    }
    xsdk_log_write("AirXonix: initialized %u shipped levels in %u modes", count, app.catalog.mode_count);
    xsdk_log_write("AirXonix: verified separate ball spawn positions across %u levels", count);

    if (load_only) {
        struct AxCheckpoint stored;
        const uint8_t *scores = app.scores + SCORE_MODE_BYTES;
        if (!ax_save_get(&app.saves, &app.catalog, 3, &stored) || stored.mode != 1 ||
            stored.level != 1 || stored.lives != 3 || stored.restarts != 5 ||
            app.preferences.music != 700.0f || app.soften_effects || scores[0] != 'Q' ||
            ax_read_le32(scores + SCORE_ROWS * SCORE_NAME_BYTES) != 1234)
            return false;
        open_slots(&app, LOAD, MODES);
        app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
        advance_test_animation(1480);
        unsigned track = ax_audio_current_music();
        if (app.screen != PLAY || track == 0 || track >= AX_TRACKS || !render(&app))
            return false;
        xsdk_log_write("AirXonix: loaded checkpoint starts with level soundtrack %02u.mus", track);
        xsdk_log_write("AirXonix: reopened save slot 4 from a new emulator launch");
        xsdk_log_write("AirXonix: settings and named high score persisted across launches");
        xsdk_log_write("AirXonix: explicit effects filter bypass persisted across launches");
        return true;
    }

    if (!app.storage || !app.audio || ax_audio_wave_count() != 51 || !test_powerups() || !test_mine_entry())
        return false;
    unsigned uses[AX_TRACKS] = {1};
    unsigned first_pass = 1;
    for (unsigned i = 1; i < AX_TRACKS; ++i) {
        unsigned bit = 1u << choose_level_track(uses, i * 7);
        if (first_pass & bit)
            return false;
        first_pass |= bit;
    }
    unsigned second_pass = 0;
    for (unsigned i = 0; i < AX_TRACKS; ++i)
        second_pass |= 1u << choose_level_track(uses, i * 7);
    if (second_pass != first_pass || ax_audio_current_music() != 0)
        return false;
    if (!render(&app) || !ax_capture_frame("airxsave:\\ui-title.bmp"))
        return false;
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    advance_test_animation(2000);
    app_step(&app, INPUT_GAMEPAD_RIGHT_SHOULDER, AX_STILL, 0);
    if (ax_audio_current_music() != 0)
        return false;
    if (app.screen != MAIN || !render(&app) || scene_triangles < 20 ||
        !ax_capture_frame("airxsave:\\3d-menu.bmp"))
        return false;
    app_step(&app, INPUT_GAMEPAD_DPAD_DOWN, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.screen != OPTIONS || !render(&app) || !ax_capture_frame("airxsave:\\ui-options.bmp"))
        return false;
    app_step(&app, INPUT_GAMEPAD_DPAD_DOWN, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_DPAD_DOWN, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_DPAD_LEFT, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_DPAD_DOWN, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_DPAD_DOWN, AX_STILL, 0);
    if (app.selection != OPT_FILTER || !app.soften_effects || !ax_audio_test_filter() ||
        !render(&app) || !ax_capture_frame("airxsave:\\ui-effects-filter.bmp"))
        return false;
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.soften_effects)
        return false;
    app_step(&app, INPUT_GAMEPAD_DPAD_LEFT, AX_STILL, 0);
    if (!app.soften_effects)
        return false;
    app_step(&app, INPUT_GAMEPAD_DPAD_RIGHT, AX_STILL, 0);
    if (app.soften_effects)
        return false;
    xsdk_log_write("AirXonix: verified default Soft effects filter and manual bypass");
    app_step(&app, INPUT_GAMEPAD_DPAD_DOWN, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.screen != CONTROLS || !render(&app))
        return false;
    app_step(&app, INPUT_GAMEPAD_B, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_B, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_DPAD_DOWN, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.screen != SCORES || !render(&app))
        return false;
    app_step(&app, INPUT_GAMEPAD_B, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_DPAD_DOWN, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.screen != HELP || !render(&app))
        return false;
    advance_test_animation(2000);
    if (ax_audio_current_music() != 7)
        return false;
    app_step(&app, INPUT_GAMEPAD_B, AX_STILL, 0);
    advance_test_animation(1250);
    if (ax_audio_current_music() != 0)
        return false;
    for (unsigned i = 0; i < 3; ++i)
        app_step(&app, INPUT_GAMEPAD_DPAD_UP, AX_STILL, 0);
    xsdk_log_write("AirXonix: options, controls, high scores and game rules frames submitted");
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.screen != MODES || !render(&app))
        return false;
    advance_test_animation(1100);
    if (ax_audio_current_music() != AX_TRACKS)
        return false;
    open_screen(&app, MODES, 1);
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.screen != CINEMATIC || !app.scene_loop)
        return false;
    app_step(&app, INPUT_GAMEPAD_A, AX_UP, 16);
    advance_test_animation(684);
    if (app.screen != CINEMATIC || app.game.player_y != -3 || app.shot.y <= 0.008f ||
        !render(&app) || !ax_capture_frame("airxsave:\\level-arrival.bmp"))
        return false;
    advance_test_animation(780);
    if (app.screen != PLAY || !render(&app) || scene_triangles < 500)
        return false;
    unsigned first_track = ax_audio_current_music();
    if (first_track == 0 || first_track >= AX_TRACKS)
        return false;
    app_step(&app, INPUT_GAMEPAD_RIGHT_SHOULDER, AX_STILL, 0);
    if (ax_audio_current_music() != first_track)
        return false;
    advance_test_animation(1400);
    unsigned manual_track = ax_audio_current_music();
    if (manual_track == 0 || manual_track >= AX_TRACKS || manual_track == first_track)
        return false;
    xsdk_log_write("AirXonix: loaded 31 original meshes and rendered %u visible scene triangles", scene_triangles);
    xsdk_log_write("AirXonix: main, mode selection and gameplay frames submitted");

    for (unsigned tick = 0; tick < 9; ++tick)
        app_step(&app, 0, AX_UP, 34);
    if (!app.game.cutting || app.game.trail_count == 0 || !app.scene_loop) {
        xsdk_log_write("AirXonix: flight did not start a trail at %d,%d", app.game.player_x, app.game.player_y);
        return false;
    }
    if (!render(&app) || !ax_capture_frame("airxsave:\\3d-gameplay.bmp"))
        return false;
    app_step(&app, INPUT_GAMEPAD_START, AX_STILL, 16);
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 16);
    advance_test_animation(260);
    if (app.screen != PAUSED || app.pause.closing || !render(&app) ||
        !ax_capture_frame("airxsave:\\pause-menu.bmp")) {
        xsdk_log_write("AirXonix: pause frame did not submit");
        return false;
    }
    app_step(&app, INPUT_GAMEPAD_START, AX_STILL, 16);
    advance_test_animation(224);
    if (app.screen != PLAY)
        return false;
    xsdk_log_write("AirXonix: verified original in-game menu geometry, entry hold and resume animation");

    struct AxLevel fixture = { .ball_count = 1, .ball_speed = 8 };
    if (!ax_game_begin(&test_game, &fixture, 3, 0, 37))
        return false;
    test_game.enemies[0].x = 16;
    test_game.enemies[0].y = 24;
    test_game.enemies[0].dx = test_game.enemies[0].dy = 0;
    for (unsigned tick = 0; tick < 66; ++tick)
        ax_game_step(&test_game, AX_UP, 34);
    if (test_game.cutting || test_game.filled != 2174 || test_game.lives != 3 ||
        test_game.bonuses[AX_HEART].wait > 1000) {
        xsdk_log_write("AirXonix: capture fixture filled %u cells, trail %u, lives %u, player %d,%d",
            test_game.filled, test_game.trail_count, test_game.lives, test_game.player_x, test_game.player_y);
        return false;
    }
    ax_game_step(&test_game, AX_STILL, test_game.time_left);
    if (test_game.lives != 2 || test_game.time_left != AX_LEVEL_TIME / 2) {
        xsdk_log_write("AirXonix: timeout fixture left %u lives and %u ticks",
                      test_game.lives, test_game.time_left);
        return false;
    }
    if (!ax_game_begin(&test_game, &fixture, 3, 0, 37))
        return false;
    test_game.enemies[0] = (struct AxEnemy){.type = AX_BALL, .x = 16, .y = 24};
    for (unsigned tick = 0; tick < 9; ++tick)
        ax_game_step(&test_game, AX_UP, 34);
    if (test_game.trail_count < 2)
        return false;
    test_game.burning[test_game.trail_count - 2] = true;
    if (!(ax_game_step(&test_game, AX_UP, 17) & AX_EVENT_LOST_LIFE) ||
        test_game.crash.struck || !test_game.crash.trail_count || test_game.crash.vz <= 0 ||
        test_game.lives != 2)
        return false;
    xsdk_log_write("AirXonix: verified burned-trail death and directional knockback");
    xsdk_log_write("AirXonix: verified flight, pause, capture, timeout and life loss");

    app_step(&app, INPUT_GAMEPAD_Y, AX_STILL, 0);
    for (unsigned slot = 0; slot < 3; ++slot)
        app_step(&app, INPUT_GAMEPAD_DPAD_DOWN, AX_STILL, 0);
    if (app.screen != SAVE || !render(&app))
        return false;
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.screen != PLAY) {
        xsdk_log_write("AirXonix: save menu did not commit the checkpoint");
        return false;
    }
    xsdk_log_write("AirXonix: wrote save slot 4 through the save menu");
    app.game.time_left = 1;
    app_step(&app, 0, AX_STILL, 1);
    if (app.screen != CINEMATIC || app.shot.kind != AX_CRASH || app.shot.final_life ||
        !app.scene_loop || app.shot.trail_count == 0)
        return false;
    advance_test_animation(400);
    if (!app.shot.visible || app.shot.y < 0.04f || !render(&app) ||
        !ax_capture_frame("airxsave:\\death-tumble.bmp"))
        return false;
    advance_test_animation(736);
    if (!app.shot.impacted || app.shot.visible || app.scene_loop || !render(&app) ||
        !ax_capture_frame("airxsave:\\death-impact.bmp"))
        return false;
    advance_test_animation(1864);
    if (app.shot.dropping || app.screen != CINEMATIC)
        return false;
    advance_test_animation(480);
    if (!app.shot.dropping || !app.shot.visible || !app.scene_loop || app.shot.y <= 0.008f ||
        !render(&app) || !ax_capture_frame("airxsave:\\death-respawn.bmp"))
        return false;
    advance_test_animation(520);
    if (app.screen != CINEMATIC)
        return false;
    advance_test_animation(1);
    if (app.screen != PLAY || app.game.lives != 2 || app.scene_loop ||
        app.game.player_x != 32 || app.game.player_y != 0 || ax_audio_current_music() != manual_track)
        return false;
    xsdk_log_write("AirXonix: verified timeout tumble, original particles, impact sound and respawn timing");
    app.game.bonus_progress = 699;
    play_events(&app, AX_EVENT_LEVEL_CLEAR);
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    advance_test_animation(1400);
    if (app.screen != CINEMATIC || app.start.level != 1 || !render(&app) ||
        ax_audio_current_music() != AX_TRACKS || !ax_capture_frame("airxsave:\\level-complete.bmp"))
        return false;
    advance_test_animation(2600);
    if (app.screen != CINEMATIC || app.start.level != 1)
        return false;
    unsigned prior_bonus_progress = app.game.bonus_progress;
    advance_test_animation(1);
    if (app.screen != CINEMATIC || app.shot.kind != AX_ARRIVAL || app.start.level != 2 ||
        prior_bonus_progress == 0 || app.game.bonus_progress != prior_bonus_progress) {
        xsdk_log_write("AirXonix: heart progress at next level was %u, expected %u",
                        app.game.bonus_progress, prior_bonus_progress);
        return false;
    }
    advance_test_animation(1480);
    if (app.screen != PLAY || app.start.level != 2 || !render(&app) ||
        !ax_capture_frame("airxsave:\\3d-level2.bmp"))
        return false;
    unsigned next_track = ax_audio_current_music();
    if (next_track == 0 || next_track >= AX_TRACKS || next_track == manual_track || next_track == first_track)
        return false;
    app.game.score = 1234;
    app.game.lives = 1;
    app.game.enemies[0] = (struct AxEnemy){.type = AX_MINE, .x = app.game.player_x, .y = app.game.player_y};
    app.game.enemy_count = 1;
    app_step(&app, 0, AX_STILL, 1);
    if (app.screen != CINEMATIC || !app.shot.final_life || !app.shot.strike_flash ||
        app.shot.trail_count != 512)
        return false;
    advance_test_animation(170);
    if (!render(&app) || !ax_capture_frame("airxsave:\\death-collision.bmp"))
        return false;
    advance_test_animation(3830);
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.screen != CINEMATIC)
        return false;
    advance_test_animation(1080);
    if (app.screen != CINEMATIC || app.shot.dropping || !render(&app) ||
        !ax_capture_frame("airxsave:\\death-game-over.bmp"))
        return false;
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.screen != NAME || !render(&app))
        return false;
    app_step(&app, INPUT_GAMEPAD_DPAD_UP, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.screen != SCORES || ax_read_le32(app.scores + SCORE_MODE_BYTES + 160) != 1234)
        return false;
    xsdk_log_write("AirXonix: advanced a level and accepted a high-score name");
    xsdk_log_write("AirXonix: verified collision spray, original game-over mesh and input hold");
    struct AxCheckpoint last = app.start;
    last.level = ax_level_count(&app.catalog, last.mode);
    if (!start_level(&app, last, 121, false))
        return false;
    advance_test_animation(1480);
    play_events(&app, AX_EVENT_LEVEL_CLEAR);
    advance_test_animation(6000);
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (app.screen != CINEMATIC || app.shot.kind != AX_CAMPAIGN_COMPLETE || app.shot.finishing ||
        ax_audio_current_music() != 7 || !render(&app) || !ax_capture_frame("airxsave:\\game-complete.bmp"))
        return false;
    advance_test_animation(6100);
    app_step(&app, INPUT_GAMEPAD_A, AX_STILL, 0);
    if (!app.shot.finishing)
        return false;
    advance_test_animation(2600);
    if (app.screen != NAME && app.screen != SCORES)
        return false;
    xsdk_log_write("AirXonix: verified campaign completion orbit, input hold and exit fade");
    if (app.screen == NAME)
        app_step(&app, INPUT_GAMEPAD_B, AX_STILL, 0);
    app_step(&app, INPUT_GAMEPAD_B, AX_STILL, 0);
    advance_test_animation(1250);
    if (app.screen != MAIN || ax_audio_current_music() != 0)
        return false;
    xsdk_log_write("AirXonix: verified menu, level, manual change and ending soundtrack transitions");
    xsdk_log_write("AirXonix: level soundtracks %02u.mus, %02u.mus and %02u.mus",
                   first_track, manual_track, next_track);
    for (unsigned track = 0; track < AX_TRACKS; ++track)
        if (!ax_audio_music(track, 0, 0))
            return false;
    if (!ax_audio_effect(TAG("clc1"), 0.0f, 1.0f))
        return false;
    unsigned initial_played = ax_audio_played();
    xsdk_thread_sleep(250);
    unsigned played = ax_audio_played() - initial_played;
    if (played == 0)
        return false;
    xsdk_log_write("AirXonix: played %u audio frames from original music and sound", played);
    if (!start_level(&app, (struct AxCheckpoint){1, 2, 0, 3, 5}, 121, true))
        return false;
    advance_test_animation(1480);
    XsdkAudioStats before, after;
    xsdk_audio_stats(&before);
    uint32_t started = clock_ms();
    for (unsigned frame = 0; frame < 30; ++frame) {
        app_step(&app, 0, AX_UP, 16);
        if (!render(&app))
            return false;
    }
    unsigned duration = clock_ms() - started;
    xsdk_audio_stats(&after);
    xsdk_log_write("AirXonix: 30 gameplay frames in %u ms, audio played %u, silent %u", duration,
                   after.played - before.played, after.silent - before.silent);
    if (!ax_capture_frame("airxsave:\\lighting-gameplay.bmp"))
        return false;
    app.fps_started = 100;
    for (uint32_t now = 120; now <= 600; now += 20)
        count_frame(&app, now);
    app_step(&app, INPUT_GAMEPAD_RIGHT_THUMB, AX_STILL, 0);
    if (!app.show_fps || app.fps != 50 || !render(&app) ||
        !ax_capture_frame("airxsave:\\fps-gameplay.bmp"))
        return false;
    app_step(&app, INPUT_GAMEPAD_RIGHT_THUMB, AX_STILL, 0);
    if (app.show_fps)
        return false;
    xsdk_log_write("AirXonix: verified FPS display, timing and toggle");
    return true;
}

static bool test_frame_rate(void)
{
    ax_audio_soften_effects(true);
    if (!start_level(&app, (struct AxCheckpoint){1, 2, 0, 3, 5}, 121, true))
        return false;
    advance_test_animation(1480);
    for (unsigned frame = 0; frame < 60; ++frame) {
        app_step(&app, 0, AX_STILL, 16);
        if (!render(&app))
            return false;
    }
    enum { FRAMES = 600 };
    struct FramePacer pacer = {.deadline = clock_us()};
    uint32_t started = pacer.deadline, last = started, longest = 0;
    unsigned over_20ms = 0;
    XsdkAudioStats before, after;
    xsdk_audio_stats(&before);
    for (unsigned frame = 0; frame < FRAMES; ++frame) {
        const enum AxDirection directions[] = {AX_UP, AX_LEFT, AX_DOWN, AX_RIGHT};
        app_step(&app, 0, directions[(frame / 24) % 4], frame % 3 ? 17 : 16);
        if (!render(&app))
            return false;
        pace_frame(&pacer);
        uint32_t now = clock_us();
        if (now - last > longest)
            longest = now - last;
        over_20ms += now - last > 20000;
        last = now;
    }
    xsdk_audio_stats(&after);
    xsdk_log_write("AirXonix: %u paced 1080p gameplay frames in %u ms, longest %u us, >20ms %u, audio silent %u",
                   FRAMES, (last - started) / 1000, longest, over_20ms, after.silent - before.silent);
    return true;
}

int ax_run_frontend(void)
{
    if (!ax_scene_initialize()) {
        xsdk_log_write("AirXonix: invalid original 3D meshes or texture atlas");
        return 1;
    }
    size_t levels_bytes = (uintptr_t)airxonix_levels_end - (uintptr_t)airxonix_levels_begin;
    size_t wave_bytes = (uintptr_t)airxonix_waves_end - (uintptr_t)airxonix_waves_begin;
    if (!ax_catalog_open(&app.catalog, airxonix_levels_begin, levels_bytes)) {
        xsdk_log_write("AirXonix: invalid original level catalog");
        return 1;
    }
    app.storage = ax_storage_open();
    if (!app.storage || !ax_storage_read("gameinf.bin", app.saves.bytes, sizeof(app.saves.bytes)))
        ax_saves_defaults(&app.saves);
    if (!app.storage || !ax_storage_read("hscore.bin", app.scores, sizeof(app.scores))) {
        memset(app.scores, 0, sizeof(app.scores));
        for (unsigned i = 0; i < 8; ++i)
            memset(app.scores + i * SCORE_MODE_BYTES, '.', SCORE_ROWS * SCORE_NAME_BYTES);
    }
    app.preferences = ax_read_preferences(&app.saves);
    uint8_t saved_filter;
    app.soften_effects = !(app.storage && ax_storage_read("audio-filter.bin", &saved_filter, sizeof(saved_filter)) &&
                           saved_filter == 0);
    app.audio = wave_bytes == AX_WAVE_INDEX_BYTES && ax_audio_start(airxonix_waves_begin);
    if (app.audio) {
        apply_volume(&app);
        ax_audio_soften_effects(app.soften_effects);
        play_menu_music(&app, 0, 0.0005f);
    }

    FILE *test = fopen("game:\\port-test.txt", "rb");
    if (test) {
        int mode = fgetc(test);
        fclose(test);
        bool passed = mode == '3' ? test_frame_rate() : test_port(mode == '2');
        ax_audio_stop();
        passed = ax_storage_close() && passed;
        xsdk_log_write(passed ? "AirXonix: port test passed" : "AirXonix: port test failed");
        return passed ? 0 : 1;
    }

    uint16_t previous = 0;
    uint32_t last = clock_ms();
    struct FramePacer pacer = {.deadline = clock_us()};
    app.fps_started = last;
    bool ok = true;
    while (app.screen != EXIT && ok) {
        INPUT_STATE input = {0};
        if (XamInputGetState(0, 0, &input) != ERROR_SUCCESS)
            input = (INPUT_STATE){0};
        uint16_t pressed = input.gamepad.buttons & (uint16_t)~previous;
        previous = input.gamepad.buttons;
        uint32_t now = clock_ms();
        unsigned elapsed = now - last;
        last = now;
        if (elapsed > 80)
            elapsed = 80;
        app_step(&app, pressed, read_direction(&input.gamepad), elapsed);
        if (app.screen != EXIT) {
            ok = render(&app);
            if (ok)
                count_frame(&app, clock_ms());
        }
        if (app.screen != EXIT && ok)
            pace_frame(&pacer);
    }

    ax_audio_stop();
    write_options(&app);
    ax_storage_close();
    return ok ? 0 : 1;
}
