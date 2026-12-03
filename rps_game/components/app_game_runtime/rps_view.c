// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "private/kr_font.h"
#include "private/rps_view.h"
#include "raylib_lite_raylib.h"

/* Palette tuned for crisp RGB565 contrast on ESP-Mosaico 480x480 panel. */
static const Color COL_BG_TOP        = {14, 19, 36, 255};
static const Color COL_BG_BOTTOM     = {26, 20, 48, 255};
static const Color COL_PANEL         = {28, 36, 62, 255};
static const Color COL_PANEL_DARK    = {20, 26, 46, 255};
static const Color COL_BORDER        = {62, 78, 120, 255};
static const Color COL_TEXT_MAIN     = {245, 248, 255, 255};
static const Color COL_TEXT_MUTED    = {152, 168, 204, 255};

static const Color COL_ROCK          = {64, 172, 255, 255};
static const Color COL_ROCK_DARK     = {26, 78, 134, 255};
static const Color COL_PAPER         = {52, 214, 152, 255};
static const Color COL_PAPER_DARK    = {20, 96, 72, 255};
static const Color COL_SCISSORS      = {255, 168, 56, 255};
static const Color COL_SCISSORS_DARK = {126, 72, 20, 255};

static const Color COL_WIN           = {60, 232, 148, 255};
static const Color COL_LOSE          = {255, 92, 108, 255};
static const Color COL_DRAW          = {255, 208, 74, 255};

static const Color COL_SKIN          = {248, 234, 214, 255};
static const Color COL_SKIN_SHADE    = {212, 184, 156, 255};
static const Color COL_SKIN_OUTLINE  = {36, 44, 72, 255};

static Color choice_accent(app_rps_choice_t choice)
{
    switch (choice) {
    case APP_RPS_ROCK:     return COL_ROCK;
    case APP_RPS_PAPER:    return COL_PAPER;
    case APP_RPS_SCISSORS: return COL_SCISSORS;
    default:               return COL_BORDER;
    }
}

static Color choice_dark(app_rps_choice_t choice)
{
    switch (choice) {
    case APP_RPS_ROCK:     return COL_ROCK_DARK;
    case APP_RPS_PAPER:    return COL_PAPER_DARK;
    case APP_RPS_SCISSORS: return COL_SCISSORS_DARK;
    default:               return COL_PANEL_DARK;
    }
}

static const char *choice_label(app_rps_choice_t choice, app_rps_lang_t lang)
{
    if (lang == APP_RPS_LANG_KO) {
        switch (choice) {
        case APP_RPS_ROCK:     return "\xEB\xB0\x94\xEC\x9C\x84";         /* 바위 */
        case APP_RPS_PAPER:    return "\xEB\xB3\xB4";                     /* 보 */
        case APP_RPS_SCISSORS: return "\xEA\xB0\x80\xEC\x9C\x84";         /* 가위 */
        default:               return "\xEC\xA4\x80\xEB\xB9\x84";         /* 준비 */
        }
    }
    switch (choice) {
    case APP_RPS_ROCK:     return "ROCK";
    case APP_RPS_PAPER:    return "PAPER";
    case APP_RPS_SCISSORS: return "SCISSORS";
    default:               return "READY";
    }
}

static const char *matchup_caption(app_rps_choice_t player, app_rps_choice_t cpu,
                                   app_rps_outcome_t outcome, app_rps_lang_t lang)
{
    if (lang == APP_RPS_LANG_KO) {
        if (outcome == APP_RPS_OUTCOME_DRAW) {
            return "비겼어요! 다시 한 판!";
        }
        app_rps_choice_t winner = (outcome == APP_RPS_OUTCOME_PLAYER_WIN) ? player : cpu;
        if (winner == APP_RPS_ROCK) {
            return "바위가 가위를 이겼어요!";
        }
        if (winner == APP_RPS_PAPER) {
            return "보가 바위를 감쌌어요!";
        }
        if (winner == APP_RPS_SCISSORS) {
            return "가위가 보를 잘랐어요!";
        }
        return "";
    }
    if (outcome == APP_RPS_OUTCOME_DRAW) {
        return "SAME HAND - PLAY AGAIN!";
    }
    app_rps_choice_t winner = (outcome == APP_RPS_OUTCOME_PLAYER_WIN) ? player : cpu;
    if (winner == APP_RPS_ROCK) {
        return "ROCK CRUSHES SCISSORS";
    }
    if (winner == APP_RPS_PAPER) {
        return "PAPER WRAPS ROCK";
    }
    if (winner == APP_RPS_SCISSORS) {
        return "SCISSORS CUT PAPER";
    }
    return "";
}

static void draw_ascii_centered(const char *text, int cx, int y, int font_size, Color color)
{
    int tw = MeasureText(text, font_size);
    DrawText(text, cx - tw / 2, y, font_size, color);
}

static void draw_ui_text(app_rps_lang_t lang, const char *ko_text, const char *en_text,
                         int cx, int y, int en_size, bool ko_large, Color color)
{
    if (lang == APP_RPS_LANG_KO) {
        kr_font_draw_centered(ko_text, cx, y, ko_large, color);
    } else {
        draw_ascii_centered(en_text, cx, y, en_size, color);
    }
}

static void draw_capsule(Vector2 a, Vector2 b, float radius, Color fill, Color outline)
{
    DrawLineEx(a, b, (radius + 2.0f) * 2.0f, outline);
    DrawCircle((int)a.x, (int)a.y, radius + 2.0f, outline);
    DrawCircle((int)b.x, (int)b.y, radius + 2.0f, outline);

    DrawLineEx(a, b, radius * 2.0f, fill);
    DrawCircle((int)a.x, (int)a.y, radius, fill);
    DrawCircle((int)b.x, (int)b.y, radius, fill);
}

/* Vector illustration for ROCK (clenched fist). */
static void draw_hand_rock(int cx, int cy, float s)
{
    Rectangle wrist = {cx - 14.0f * s, cy + 16.0f * s, 28.0f * s, 14.0f * s};
    DrawRectangleRounded(wrist, 0.4f, 4, COL_SKIN_SHADE);

    Rectangle palm_out = {cx - 26.0f * s, cy - 16.0f * s, 52.0f * s, 38.0f * s};
    DrawRectangleRounded(palm_out, 0.42f, 6, COL_SKIN_OUTLINE);
    Rectangle palm = {cx - 24.0f * s, cy - 14.0f * s, 48.0f * s, 34.0f * s};
    DrawRectangleRounded(palm, 0.42f, 6, COL_SKIN);

    for (int i = 0; i < 4; ++i) {
        float kx = cx - 18.0f * s + (float)i * 12.0f * s;
        float ky = cy - 15.0f * s + ((i == 0 || i == 3) ? 2.5f * s : 0.0f);
        DrawCircle((int)kx, (int)ky, 8.2f * s, COL_SKIN_OUTLINE);
        DrawCircle((int)kx, (int)ky, 6.4f * s, COL_SKIN);
        DrawLineEx((Vector2){kx - 5.5f * s, ky + 3.0f * s},
                   (Vector2){kx - 5.5f * s, ky + 10.0f * s}, 1.8f * s, COL_SKIN_SHADE);
    }

    draw_capsule((Vector2){cx - 21.0f * s, cy + 6.0f * s},
                 (Vector2){cx + 5.0f * s, cy + 3.0f * s},
                 6.2f * s, COL_SKIN_SHADE, COL_SKIN_OUTLINE);
}

/* Vector illustration for PAPER (open palm with five spread fingers). */
static void draw_hand_paper(int cx, int cy, float s)
{
    const float fx[4] = {-17.0f, -6.5f, 4.5f, 15.5f};
    const float fy[4] = {-20.0f, -29.0f, -27.0f, -18.0f};
    for (int i = 0; i < 4; ++i) {
        draw_capsule((Vector2){cx + fx[i] * s, cy + 2.0f * s},
                     (Vector2){cx + fx[i] * s, cy + fy[i] * s},
                     4.6f * s, COL_SKIN, COL_SKIN_OUTLINE);
    }

    draw_capsule((Vector2){cx - 17.0f * s, cy + 12.0f * s},
                 (Vector2){cx - 29.0f * s, cy - 2.0f * s},
                 5.0f * s, COL_SKIN, COL_SKIN_OUTLINE);

    Rectangle palm_out = {cx - 22.0f * s, cy - 3.0f * s, 44.0f * s, 32.0f * s};
    DrawRectangleRounded(palm_out, 0.45f, 6, COL_SKIN_OUTLINE);
    Rectangle palm = {cx - 20.0f * s, cy - 1.0f * s, 40.0f * s, 28.0f * s};
    DrawRectangleRounded(palm, 0.45f, 6, COL_SKIN);

    DrawLineEx((Vector2){cx - 11.0f * s, cy + 7.0f * s},
               (Vector2){cx + 12.0f * s, cy + 5.0f * s}, 2.0f * s, COL_SKIN_SHADE);
}

/* Vector illustration for SCISSORS (two-finger V sign). */
static void draw_hand_scissors(int cx, int cy, float s)
{
    draw_capsule((Vector2){cx - 7.0f * s, cy + 2.0f * s},
                 (Vector2){cx - 18.0f * s, cy - 28.0f * s},
                 5.2f * s, COL_SKIN, COL_SKIN_OUTLINE);
    draw_capsule((Vector2){cx + 5.0f * s, cy + 2.0f * s},
                 (Vector2){cx + 16.0f * s, cy - 28.0f * s},
                 5.2f * s, COL_SKIN, COL_SKIN_OUTLINE);

    Rectangle palm_out = {cx - 21.0f * s, cy - 3.0f * s, 42.0f * s, 31.0f * s};
    DrawRectangleRounded(palm_out, 0.48f, 6, COL_SKIN_OUTLINE);
    Rectangle palm = {cx - 19.0f * s, cy - 1.0f * s, 38.0f * s, 27.0f * s};
    DrawRectangleRounded(palm, 0.48f, 6, COL_SKIN);

    DrawCircle((int)(cx + 12.0f * s), (int)(cy + 3.0f * s), 7.2f * s, COL_SKIN_OUTLINE);
    DrawCircle((int)(cx + 12.0f * s), (int)(cy + 3.0f * s), 5.4f * s, COL_SKIN_SHADE);
    DrawCircle((int)(cx + 14.0f * s), (int)(cy + 13.0f * s), 6.8f * s, COL_SKIN_OUTLINE);
    DrawCircle((int)(cx + 14.0f * s), (int)(cy + 13.0f * s), 5.0f * s, COL_SKIN_SHADE);

    draw_capsule((Vector2){cx - 15.0f * s, cy + 12.0f * s},
                 (Vector2){cx + 3.0f * s, cy + 7.0f * s},
                 5.6f * s, COL_SKIN, COL_SKIN_OUTLINE);
}

static void draw_hand_icon(app_rps_choice_t choice, int cx, int cy, float scale)
{
    switch (choice) {
    case APP_RPS_ROCK:     draw_hand_rock(cx, cy, scale); break;
    case APP_RPS_PAPER:    draw_hand_paper(cx, cy, scale); break;
    case APP_RPS_SCISSORS: draw_hand_scissors(cx, cy, scale); break;
    default: break;
    }
}

void rps_view_reset(rps_view_state_t *view)
{
    if (view) {
        memset(view, 0, sizeof(*view));
    }
}

static void spawn_burst(rps_view_state_t *view, float cx, float cy, uint8_t color_id, uint32_t seed)
{
    uint32_t rng = seed ? seed : 0x13579BDFU;
    for (int i = 0; i < RPS_VIEW_MAX_SPARKS; ++i) {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        float angle = (float)i * (6.2831853f / (float)RPS_VIEW_MAX_SPARKS) +
                      (float)(rng & 15U) * 0.02f;
        float speed = 2.2f + (float)((rng >> 4) & 31U) * 0.16f;
        view->sparks[i] = (rps_spark_t) {
            .x = cx,
            .y = cy,
            .vx = cosf(angle) * speed,
            .vy = sinf(angle) * speed - 1.2f,
            .life = (uint8_t)(20U + ((rng >> 9) & 15U)),
            .max_life = 35U,
            .color_id = color_id,
        };
    }
}

void rps_view_step(rps_view_state_t *view, const app_game_snapshot_t *snap)
{
    if (!view || !snap) {
        return;
    }
    if (snap->reveal_seq != view->last_reveal_seq) {
        view->last_reveal_seq = snap->reveal_seq;
        view->flash_outcome = snap->last_outcome;
        view->flash_ticks = 18;
        if (snap->last_outcome == APP_RPS_OUTCOME_PLAYER_WIN) {
            view->shake_ticks = 8;
            spawn_burst(view, 132.0f, 196.0f, 1U, snap->tick + snap->reveal_seq * 97U);
        } else if (snap->last_outcome == APP_RPS_OUTCOME_CPU_WIN) {
            view->shake_ticks = 10;
            spawn_burst(view, 348.0f, 196.0f, 2U, snap->tick + snap->reveal_seq * 131U);
        } else if (snap->last_outcome == APP_RPS_OUTCOME_DRAW) {
            view->shake_ticks = 4;
            spawn_burst(view, 240.0f, 196.0f, 3U, snap->tick + snap->reveal_seq * 53U);
        }
    }
    if (view->shake_ticks > 0) {
        --view->shake_ticks;
    }
    if (view->flash_ticks > 0) {
        --view->flash_ticks;
    }
    for (int i = 0; i < RPS_VIEW_MAX_SPARKS; ++i) {
        rps_spark_t *sp = &view->sparks[i];
        if (sp->life > 0) {
            sp->x += sp->vx;
            sp->y += sp->vy;
            sp->vy += 0.14f;
            sp->vx *= 0.96f;
            --sp->life;
        }
    }
}

static void draw_scoreboard(const app_game_snapshot_t *snap, int w)
{
    Rectangle bar = {62.0f, 20.0f, (float)(w - 124), 68.0f};
    DrawRectangleRounded(bar, 0.34f, 8, COL_PANEL);
    DrawRectangleRoundedLines(bar, 0.34f, 8, COL_BORDER);

    app_rps_lang_t lang = snap->lang;
    char ko_buf[36];
    char en_buf[36];

    /* Player side */
    draw_ui_text(lang, "나", "YOU", 116, lang == APP_RPS_LANG_KO ? 24 : 26, 16, false, COL_WIN);
    snprintf(en_buf, sizeof(en_buf), "%u", (unsigned)snap->player_score);
    draw_ascii_centered(en_buf, 116, 44, 26, COL_TEXT_MAIN);
    for (int i = 0; i < APP_RPS_TARGET_WINS; ++i) {
        int px = 98 + i * 18;
        Color c = (i < (int)snap->player_score) ? COL_WIN : COL_PANEL_DARK;
        DrawCircle(px, 77, 5.0f, c);
        DrawCircleLines(px, 77, 5.0f, COL_WIN);
    }

    /* Center round / streak info */
    snprintf(ko_buf, sizeof(ko_buf), "라운드 %u", (unsigned)snap->round_number);
    snprintf(en_buf, sizeof(en_buf), "ROUND %u", (unsigned)snap->round_number);
    draw_ui_text(lang, ko_buf, en_buf, w / 2, lang == APP_RPS_LANG_KO ? 25 : 27, 18, false, COL_TEXT_MAIN);

    if (snap->win_streak >= 2U) {
        snprintf(ko_buf, sizeof(ko_buf), "%u연승", (unsigned)snap->win_streak);
        snprintf(en_buf, sizeof(en_buf), "STREAK x%u", (unsigned)snap->win_streak);
        draw_ui_text(lang, ko_buf, en_buf, w / 2, 48, 15, false, COL_DRAW);
    } else {
        snprintf(ko_buf, sizeof(ko_buf), "%d선승제", APP_RPS_TARGET_WINS);
        snprintf(en_buf, sizeof(en_buf), "FIRST TO %d", APP_RPS_TARGET_WINS);
        draw_ui_text(lang, ko_buf, en_buf, w / 2, 48, 14, false, COL_TEXT_MUTED);
    }
    if (snap->best_streak > 0U) {
        snprintf(ko_buf, sizeof(ko_buf), "최고 %u", (unsigned)snap->best_streak);
        snprintf(en_buf, sizeof(en_buf), "BEST %u", (unsigned)snap->best_streak);
        draw_ui_text(lang, ko_buf, en_buf, w / 2, 67, 12, false, COL_TEXT_MUTED);
    }

    /* CPU side */
    draw_ascii_centered("CPU", w - 116, 26, 16, COL_LOSE);
    snprintf(en_buf, sizeof(en_buf), "%u", (unsigned)snap->cpu_score);
    draw_ascii_centered(en_buf, w - 116, 44, 26, COL_TEXT_MAIN);
    for (int i = 0; i < APP_RPS_TARGET_WINS; ++i) {
        int px = (w - 134) + i * 18;
        Color c = (i < (int)snap->cpu_score) ? COL_LOSE : COL_PANEL_DARK;
        DrawCircle(px, 77, 5.0f, c);
        DrawCircleLines(px, 77, 5.0f, COL_LOSE);
    }
}

static void draw_fighter_medallion(int cx, int cy, app_rps_choice_t choice,
                                   bool hidden_question, bool winner_glow,
                                   bool loser_dim, const char *tag, app_rps_lang_t lang,
                                   bool tag_is_ascii, uint32_t tick)
{
    Color ring = hidden_question ? COL_BORDER : choice_accent(choice);
    Color bg = hidden_question ? COL_PANEL_DARK : choice_dark(choice);
    if (winner_glow) {
        float pulse = 58.0f + 4.0f * sinf((float)tick * 0.35f);
        DrawCircle(cx, cy, pulse, Fade(COL_WIN, 0.35f));
        ring = COL_WIN;
    } else if (loser_dim) {
        bg = ColorBrightness(bg, -0.35f);
        ring = Fade(ring, 0.55f);
    }

    DrawCircle(cx, cy, 52.0f, bg);
    DrawCircleLines(cx, cy, 52.0f, ring);
    DrawCircleLines(cx, cy, 50.0f, ring);

    if (hidden_question) {
        float bob = 3.0f * sinf((float)tick * 0.14f);
        draw_ascii_centered("?", cx, (int)(cy - 20.0f + bob), 42, COL_TEXT_MUTED);
    } else {
        draw_hand_icon(choice, cx, cy, 1.05f);
    }

    if (lang == APP_RPS_LANG_KO && !tag_is_ascii) {
        kr_font_draw_centered(tag, cx, cy + 56, false, COL_TEXT_MUTED);
    } else {
        draw_ascii_centered(tag, cx, cy + 58, 16, COL_TEXT_MUTED);
    }
}

static void draw_arena(const rps_view_state_t *view, const app_game_snapshot_t *snap, int w)
{
    int shake_x = 0;
    int shake_y = 0;
    if (view->shake_ticks > 0) {
        shake_x = ((view->shake_ticks & 1) ? 4 : -4) * view->shake_ticks / 10;
        shake_y = ((view->shake_ticks & 2) ? 2 : -2) * view->shake_ticks / 10;
    }

    Rectangle arena = {24.0f + (float)shake_x, 96.0f + (float)shake_y,
                       (float)(w - 48), 202.0f};
    DrawRectangleRounded(arena, 0.14f, 8, COL_PANEL_DARK);

    Color border = COL_BORDER;
    if (view->flash_ticks > 0) {
        if (view->flash_outcome == APP_RPS_OUTCOME_PLAYER_WIN) {
            border = COL_WIN;
        } else if (view->flash_outcome == APP_RPS_OUTCOME_CPU_WIN) {
            border = COL_LOSE;
        } else if (view->flash_outcome == APP_RPS_OUTCOME_DRAW) {
            border = COL_DRAW;
        }
    }
    DrawRectangleRoundedLines(arena, 0.14f, 8, border);

    app_rps_lang_t lang = snap->lang;
    int left_cx = 126 + shake_x;
    int right_cx = w - 126 + shake_x;
    int base_cy = 182 + shake_y;

    if (snap->phase == APP_RPS_PHASE_CHOOSE) {
        int bob = (int)(3.0f * sinf((float)snap->tick * 0.12f));
        draw_fighter_medallion(left_cx, base_cy + bob, snap->focused_choice, false,
                               false, false, choice_label(snap->focused_choice, lang),
                               lang, false, snap->tick);
        draw_fighter_medallion(right_cx, base_cy - bob, APP_RPS_NONE, true,
                               false, false, "CPU", lang, true, snap->tick);

        DrawCircle(w / 2, base_cy, 24.0f, COL_PANEL);
        DrawCircleLines(w / 2, base_cy, 24.0f, COL_BORDER);
        draw_ascii_centered("VS", w / 2, base_cy - 10, 20, COL_TEXT_MAIN);
        draw_ui_text(lang, "아래에서 손을 선택하세요", "PICK YOUR HAND BELOW",
                     w / 2, lang == APP_RPS_LANG_KO ? 265 : 268, 16, false, COL_TEXT_MUTED);
    } else if (snap->phase == APP_RPS_PHASE_SHOOT) {
        uint32_t step = snap->phase_ticks / 9U;
        uint32_t sub = snap->phase_ticks % 9U;
        float bounce = -22.0f * sinf((float)sub * 3.1415926f / 9.0f);

        draw_fighter_medallion(left_cx, base_cy + (int)bounce, APP_RPS_ROCK, false,
                               false, false, lang == APP_RPS_LANG_KO ? "나" : "YOU",
                               lang, false, snap->tick);
        draw_fighter_medallion(right_cx, base_cy + (int)bounce, APP_RPS_ROCK, false,
                               false, false, "CPU", lang, true, snap->tick);

        const char *count_txt = (step == 0U) ? "3" : ((step == 1U) ? "2" : "1");
        const char *chant_ko = (step == 0U) ? "가위..." : ((step == 1U) ? "바위..." : "보!");
        const char *chant_en = (step == 0U) ? "ROCK..." : ((step == 1U) ? "PAPER..." : "SCISSORS!");
        DrawCircle(w / 2, base_cy, 28.0f, COL_DRAW);
        draw_ascii_centered(count_txt, w / 2, base_cy - 16, 34, COL_BG_TOP);
        draw_ui_text(lang, chant_ko, chant_en, w / 2, lang == APP_RPS_LANG_KO ? 262 : 268,
                     18, true, COL_DRAW);
    } else {
        bool p_win = (snap->last_outcome == APP_RPS_OUTCOME_PLAYER_WIN);
        bool c_win = (snap->last_outcome == APP_RPS_OUTCOME_CPU_WIN);
        draw_fighter_medallion(left_cx, base_cy, snap->player_choice, false,
                               p_win, c_win, choice_label(snap->player_choice, lang),
                               lang, false, snap->tick);
        draw_fighter_medallion(right_cx, base_cy, snap->cpu_choice, false,
                               c_win, p_win, choice_label(snap->cpu_choice, lang),
                               lang, false, snap->tick);

        const char *banner_ko = "무승부";
        const char *banner_en = "DRAW!";
        Color bcol = COL_DRAW;
        if (p_win) {
            banner_ko = "승리!";
            banner_en = "WIN!";
            bcol = COL_WIN;
        } else if (c_win) {
            banner_ko = "패배";
            banner_en = "LOSE";
            bcol = COL_LOSE;
        }
        Rectangle pill = {(float)(w / 2 - 44), (float)(base_cy - 20), 88.0f, 40.0f};
        DrawRectangleRounded(pill, 0.5f, 6, bcol);
        draw_ui_text(lang, banner_ko, banner_en, w / 2,
                     lang == APP_RPS_LANG_KO ? (base_cy - 13) : (base_cy - 10),
                     22, true, COL_BG_TOP);

        const char *cap = matchup_caption(snap->player_choice, snap->cpu_choice,
                                          snap->last_outcome, lang);
        if (lang == APP_RPS_LANG_KO) {
            kr_font_draw_centered(cap, w / 2, 265, false, bcol);
        } else {
            draw_ascii_centered(cap, w / 2, 266, 16, bcol);
        }
    }

    for (int i = 0; i < RPS_VIEW_MAX_SPARKS; ++i) {
        const rps_spark_t *sp = &view->sparks[i];
        if (sp->life == 0) {
            continue;
        }
        Color sc = (sp->color_id == 1U) ? COL_WIN :
                   ((sp->color_id == 2U) ? COL_LOSE : COL_DRAW);
        float alpha = (float)sp->life / (float)sp->max_life;
        float r = 2.0f + 3.5f * alpha;
        DrawCircle((int)sp->x, (int)sp->y, r, Fade(sc, alpha));
    }
}

static void draw_choice_cards(const app_game_snapshot_t *snap, const app_rps_layout_t *layout)
{
    bool interactive = (snap->phase == APP_RPS_PHASE_CHOOSE);
    app_rps_lang_t lang = snap->lang;
    for (int i = 0; i < 3; ++i) {
        app_rps_choice_t choice = (app_rps_choice_t)(APP_RPS_ROCK + i);
        app_rps_rect_t r = layout->choice_cards[i];
        bool focused = (snap->focused_choice == choice);
        bool pressed = (snap->pressed_choice == choice);
        bool chosen = (!interactive && snap->player_choice == choice);

        float offset_y = pressed ? 4.0f : 0.0f;
        Rectangle box = {(float)r.x, (float)r.y + offset_y, (float)r.width, (float)r.height};
        Color accent = choice_accent(choice);
        Color fill = pressed ? accent :
                     (chosen ? choice_dark(choice) :
                      (focused && interactive ? ColorBrightness(choice_dark(choice), 0.18f) : COL_PANEL));
        Color border = (focused || chosen || pressed) ? accent : COL_BORDER;

        DrawRectangleRounded(box, 0.22f, 8, fill);
        DrawRectangleRoundedLines(box, 0.22f, 8, border);
        if (focused && interactive) {
            Rectangle inner = {box.x + 2.0f, box.y + 2.0f, box.width - 4.0f, box.height - 4.0f};
            DrawRectangleRoundedLines(inner, 0.20f, 6, accent);
        }

        int cx = r.x + r.width / 2;
        int icon_cy = (int)(box.y + 48.0f);
        draw_hand_icon(choice, cx, icon_cy, 0.80f);

        Color text_col = pressed ? COL_BG_TOP : COL_TEXT_MAIN;
        const char *label = choice_label(choice, lang);
        if (lang == APP_RPS_LANG_KO) {
            kr_font_draw_centered(label, cx, (int)(box.y + 89.0f), true, text_col);
        } else {
            draw_ascii_centered(label, cx, (int)(box.y + 92.0f), 18, text_col);
        }
    }
}

static void draw_match_over_panel(const app_game_snapshot_t *snap, const app_rps_layout_t *layout,
                                  int w)
{
    app_rps_lang_t lang = snap->lang;
    bool player_won = (snap->player_score >= APP_RPS_TARGET_WINS);
    Color headline_col = player_won ? COL_WIN : COL_LOSE;

    draw_ui_text(lang,
                 player_won ? "매치 최종 승리!" : "CPU 매치 승리",
                 player_won ? "MATCH VICTORY!" : "CPU WINS MATCH",
                 w / 2, lang == APP_RPS_LANG_KO ? 304 : 306, 26, true, headline_col);

    app_rps_rect_t btn = layout->play_again_button;
    float dy = snap->play_again_pressed ? 3.0f : 0.0f;
    Rectangle box = {(float)btn.x, (float)btn.y + dy, (float)btn.width, (float)btn.height};
    Color fill = snap->play_again_pressed ? ColorBrightness(headline_col, -0.15f) : headline_col;
    DrawRectangleRounded(box, 0.40f, 8, fill);
    draw_ui_text(lang, "다시 하기", "PLAY AGAIN", btn.x + btn.width / 2,
                 (int)(box.y + (lang == APP_RPS_LANG_KO ? 20.0f : 22.0f)), 24, true, COL_BG_TOP);

    char ko_stats[64];
    char en_stats[64];
    snprintf(ko_stats, sizeof(ko_stats), "전적 %u승 %u패   무승부 %u",
             (unsigned)snap->match_wins, (unsigned)snap->match_losses,
             (unsigned)snap->draw_count);
    snprintf(en_stats, sizeof(en_stats), "MATCHES %uW - %uL   DRAWS %u",
             (unsigned)snap->match_wins, (unsigned)snap->match_losses,
             (unsigned)snap->draw_count);
    draw_ui_text(lang, ko_stats, en_stats, w / 2, 414, 14, false, COL_TEXT_MUTED);
}

static void draw_footer_controls(const app_game_snapshot_t *snap, const app_rps_layout_t *layout)
{
    app_rps_lang_t lang = snap->lang;

    /* Reset pill */
    app_rps_rect_t rr = layout->reset_button;
    Rectangle rbox = {(float)rr.x, (float)rr.y, (float)rr.width, (float)rr.height};
    Color rfill = snap->reset_pressed ? COL_BORDER : COL_PANEL_DARK;
    DrawRectangleRounded(rbox, 0.48f, 6, rfill);
    DrawRectangleRoundedLines(rbox, 0.48f, 6, COL_BORDER);
    draw_ui_text(lang, "초기화", "RESET", rr.x + rr.width / 2,
                 rr.y + (lang == APP_RPS_LANG_KO ? 5 : 7), 14, false, COL_TEXT_MUTED);

    /* Segmented Language toggle pill: 한글 | EN */
    app_rps_rect_t lr = layout->lang_button;
    Rectangle lbox = {(float)lr.x, (float)lr.y, (float)lr.width, (float)lr.height};
    DrawRectangleRounded(lbox, 0.48f, 6, snap->lang_pressed ? COL_PANEL : COL_PANEL_DARK);
    DrawRectangleRoundedLines(lbox, 0.48f, 6, COL_ROCK);

    float half_w = (float)(lr.width / 2) - 3.0f;
    Rectangle active_seg = {
        (float)lr.x + (lang == APP_RPS_LANG_KO ? 3.0f : (float)(lr.width / 2)),
        (float)lr.y + 3.0f,
        half_w,
        (float)lr.height - 6.0f
    };
    DrawRectangleRounded(active_seg, 0.45f, 6, COL_ROCK);

    int left_cx = lr.x + lr.width / 4 + 1;
    int right_cx = lr.x + (lr.width * 3) / 4 - 1;
    kr_font_draw_centered("한글", left_cx, lr.y + 5, false,
                          lang == APP_RPS_LANG_KO ? COL_BG_TOP : COL_TEXT_MUTED);
    draw_ascii_centered("EN", right_cx, lr.y + 7, 14,
                        lang == APP_RPS_LANG_EN ? COL_BG_TOP : COL_TEXT_MUTED);
}

static void draw_pause_overlay(app_rps_lang_t lang, int w, int h)
{
    DrawRectangle(0, 0, w, h, Fade(COL_BG_TOP, 0.72f));
    Rectangle card = {(float)(w / 2 - 114), (float)(h / 2 - 48), 228.0f, 96.0f};
    DrawRectangleRounded(card, 0.25f, 8, COL_PANEL);
    DrawRectangleRoundedLines(card, 0.25f, 8, COL_DRAW);
    draw_ui_text(lang, "일시정지", "PAUSED", w / 2,
                 h / 2 - (lang == APP_RPS_LANG_KO ? 28 : 26), 30, true, COL_DRAW);
    draw_ui_text(lang, "P 키로 계속하기", "PRESS P TO RESUME", w / 2,
                 h / 2 + 13, 14, false, COL_TEXT_MUTED);
}

void rps_view_render(const rps_view_state_t *view, const app_game_snapshot_t *snap,
                     const app_rps_layout_t *layout, int width, int height)
{
    DrawRectangleGradientV(0, 0, width, height, COL_BG_TOP, COL_BG_BOTTOM);

    draw_scoreboard(snap, width);
    draw_arena(view, snap, width);

    if (snap->phase == APP_RPS_PHASE_MATCH_OVER) {
        draw_match_over_panel(snap, layout, width);
    } else {
        draw_choice_cards(snap, layout);
    }

    draw_footer_controls(snap, layout);

    if (snap->paused) {
        draw_pause_overlay(snap->lang, width, height);
    }
}
