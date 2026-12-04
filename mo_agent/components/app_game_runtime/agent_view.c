// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "private/agent_view.h"
#include "private/kr_font.h"
#include "private/qr_encode.h"
#include "raylib_lite_raylib.h"

static const Color C_BG          = {  7,  10,  20, 255};
static const Color C_CARD        = { 17,  24,  42, 255};
static const Color C_CARD_DARK   = { 12,  17,  32, 255};
static const Color C_BORDER      = { 44,  62,  98, 255};
static const Color C_TEXT        = {238, 244, 255, 255};
static const Color C_TEXT_DIM    = {144, 162, 196, 255};
static const Color C_TEXT_OFF    = { 76,  92, 122, 255};
static const Color C_CYAN        = { 44, 214, 255, 255};
static const Color C_GREEN       = { 46, 226, 146, 255};
static const Color C_VIOLET      = {162, 108, 255, 255};
static const Color C_AMBER       = {255, 194,  66, 255};
static const Color C_RED         = {255,  74,  92, 255};
static const Color C_SMILE_YEL   = {255, 224,  28, 255};
static const Color C_SMILE_DARK  = { 18,  16,  10, 255};

/* Cached QR matrix so we only encode when setup_url changes */
static qr_matrix_t s_qr_cache;
static char s_qr_cached_url[AGENT_URL_MAX_LEN];

/* Latest recognized camera scene thumbnail (88x88 RGB565, ~15 KB) */
static uint16_t s_thumb_rgb565[AGENT_VIEW_THUMB_W * AGENT_VIEW_THUMB_H];
static bool s_thumb_valid = false;

void agent_view_set_photo_thumb(const uint16_t *rgb565, int w, int h)
{
    if (!rgb565 || w != AGENT_VIEW_THUMB_W || h != AGENT_VIEW_THUMB_H) {
        s_thumb_valid = false;
        return;
    }
    memcpy(s_thumb_rgb565, rgb565, sizeof(s_thumb_rgb565));
    s_thumb_valid = true;
}

void agent_view_clear_photo_thumb(void)
{
    s_thumb_valid = false;
}

static inline Color rgb565_to_color(uint16_t p)
{
    uint8_t r = (uint8_t)((p >> 8) & 0xF8U);
    uint8_t g = (uint8_t)((p >> 3) & 0xFCU);
    uint8_t b = (uint8_t)((p << 3) & 0xF8U);
    r |= (r >> 5);
    g |= (g >> 6);
    b |= (b >> 5);
    return (Color){r, g, b, 255};
}

static void draw_photo_thumb(int x, int y, int scale, Color border_col)
{
    if (!s_thumb_valid || scale < 1) return;
    int w = AGENT_VIEW_THUMB_W * scale;
    int h = AGENT_VIEW_THUMB_H * scale;

    /* Subtle dark backing + frame */
    Rectangle outer = {(float)(x - 2), (float)(y - 2), (float)(w + 4), (float)(h + 4)};
    DrawRectangleRounded(outer, 0.10f, 4, C_CARD_DARK);

    if (scale == 1) {
        for (int py = 0; py < AGENT_VIEW_THUMB_H; ++py) {
            const uint16_t *row = &s_thumb_rgb565[py * AGENT_VIEW_THUMB_W];
            for (int px = 0; px < AGENT_VIEW_THUMB_W; ++px) {
                DrawPixel(x + px, y + py, rgb565_to_color(row[px]));
            }
        }
    } else {
        for (int py = 0; py < AGENT_VIEW_THUMB_H; ++py) {
            const uint16_t *row = &s_thumb_rgb565[py * AGENT_VIEW_THUMB_W];
            for (int px = 0; px < AGENT_VIEW_THUMB_W; ++px) {
                DrawRectangle(x + px * scale, y + py * scale, scale, scale,
                              rgb565_to_color(row[px]));
            }
        }
    }
    DrawRectangleRoundedLines(outer, 0.10f, 4, border_col);
}

#ifndef RAYLIB_LITE_GAME_NATIVE
/* Host simulator mock scene thumbnail so preview screenshots show the full Vision UI */
static void ensure_sim_mock_thumb(void)
{
    if (s_thumb_valid) return;
    for (int y = 0; y < AGENT_VIEW_THUMB_H; ++y) {
        for (int x = 0; x < AGENT_VIEW_THUMB_W; ++x) {
            int r = 28 + (y * 90) / AGENT_VIEW_THUMB_H;
            int g = 52 + ((AGENT_VIEW_THUMB_W - x) * 100) / AGENT_VIEW_THUMB_W;
            int b = 96 + (y * 110) / AGENT_VIEW_THUMB_H;
            /* Draw a stylized coffee cup & desk horizon in the mock photo */
            if (y > 58) {
                r = 66; g = 52; b = 42;
            }
            if (x >= 30 && x <= 58 && y >= 32 && y <= 64) {
                r = 225; g = 232; b = 240;
            }
            if (x >= 33 && x <= 55 && y >= 36 && y <= 41) {
                r = 110; g = 68; b = 36;
            }
            if (x >= 59 && x <= 66 && y >= 40 && y <= 55 &&
                (x >= 64 || y <= 42 || y >= 53)) {
                r = 210; g = 218; b = 228;
            }
            s_thumb_rgb565[y * AGENT_VIEW_THUMB_W + x] =
                (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
        }
    }
    s_thumb_valid = true;
}
#endif

static void ensure_qr_cached(const char *url)
{
    if (!url || !url[0]) return;
    if (strcmp(s_qr_cached_url, url) == 0 && s_qr_cache.size > 0) {
        return;
    }
    if (qr_encode_text(url, &s_qr_cache)) {
        size_t n = strlen(url);
        if (n >= sizeof(s_qr_cached_url)) n = sizeof(s_qr_cached_url) - 1U;
        memcpy(s_qr_cached_url, url, n);
        s_qr_cached_url[n] = '\0';
    }
}

static void draw_button(int x, int y, int w, int h, const char *label,
                        Color bg, Color border, Color text_col, int scale)
{
    Rectangle r = {(float)x, (float)y, (float)w, (float)h};
    DrawRectangleRounded(r, 0.36f, 6, bg);
    DrawRectangleRoundedLines(r, 0.36f, 6, border);
    int th = 16 * scale;
    kr_draw_text_centered(label, x + w / 2, y + (h - th) / 2, scale, text_col);
}

static void draw_smooth_stroke(Vector2 a, Vector2 b, float thick, Color col);
static void draw_smooth_arc(float cx, float cy, float r, float deg0, float deg1,
                            float thick, int segs, Color col);

/* Circular minimalist line-art Camera button (matches Mic & TTS circular dock look & feel) */
static void draw_camera_button(int cx, int cy, float r, bool on)
{
    Color bg = on ? (Color){16, 48, 42, 255} : C_CARD;
    Color bd = on ? C_GREEN : C_BORDER;
    Color fg = on ? WHITE : C_TEXT_OFF;

    if (on) {
        DrawCircle(cx, cy, r + 3.0f, Fade(C_GREEN, 0.14f));
    }
    DrawCircle(cx, cy, r, bg);
    draw_smooth_arc((float)cx, (float)cy, r, 0.0f, 360.0f, on ? 2.4f : 1.6f, 36, bd);

    /* Minimalist rounded camera body outline (32x22) + sleek viewfinder bump */
    float sw = 2.8f;
    float bx0 = (float)(cx - 15), bx1 = (float)(cx + 15);
    float by0 = (float)(cy - 8),  by1 = (float)(cy + 12);
    float cr = 4.5f;

    /* Top viewfinder bump (smooth trapezoid line) */
    draw_smooth_stroke((Vector2){(float)(cx - 7), by0}, (Vector2){(float)(cx - 4.5f), by0 - 4.5f}, sw, fg);
    draw_smooth_stroke((Vector2){(float)(cx - 4.5f), by0 - 4.5f}, (Vector2){(float)(cx + 4.5f), by0 - 4.5f}, sw, fg);
    draw_smooth_stroke((Vector2){(float)(cx + 4.5f), by0 - 4.5f}, (Vector2){(float)(cx + 7), by0}, sw, fg);

    /* Rounded body perimeter */
    draw_smooth_stroke((Vector2){bx0 + cr, by0}, (Vector2){(float)(cx - 7), by0}, sw, fg);
    draw_smooth_stroke((Vector2){(float)(cx + 7), by0}, (Vector2){bx1 - cr, by0}, sw, fg);
    draw_smooth_stroke((Vector2){bx0 + cr, by1}, (Vector2){bx1 - cr, by1}, sw, fg);
    draw_smooth_stroke((Vector2){bx0, by0 + cr}, (Vector2){bx0, by1 - cr}, sw, fg);
    draw_smooth_stroke((Vector2){bx1, by0 + cr}, (Vector2){bx1, by1 - cr}, sw, fg);
    draw_smooth_arc(bx0 + cr, by0 + cr, cr, 180.0f, 270.0f, sw, 6, fg);
    draw_smooth_arc(bx1 - cr, by0 + cr, cr, 270.0f, 360.0f, sw, 6, fg);
    draw_smooth_arc(bx1 - cr, by1 - cr, cr, 0.0f,   90.0f,  sw, 6, fg);
    draw_smooth_arc(bx0 + cr, by1 - cr, cr, 90.0f,  180.0f, sw, 6, fg);

    /* Crisp circular lens ring + glowing active center dot when ON */
    draw_smooth_arc((float)cx, (float)(cy + 2), 6.2f, 0.0f, 360.0f, 2.5f, 20, on ? C_GREEN : fg);
    if (on) {
        DrawCircle(cx, cy + 2, 2.4f, C_GREEN);
        DrawCircle(cx + 10, cy - 3, 1.8f, C_GREEN);
    } else {
        /* Clean OFF diagonal slash */
        draw_smooth_stroke((Vector2){(float)(cx - 16), (float)(cy - 14)},
                           (Vector2){(float)(cx + 16), (float)(cy + 14)}, 2.4f, C_TEXT_OFF);
    }
}

/* Circular minimalist Microphone button (inspired by reference circular outline mic) */
static void draw_mic_button(int cx, int cy, float r, const app_game_snapshot_t *snap)
{
    bool listening = (snap->status == AGENT_STATUS_LISTENING);
    bool busy = (snap->status == AGENT_STATUS_TRANSCRIBING || snap->status == AGENT_STATUS_THINKING);
    bool speaking = (snap->status == AGENT_STATUS_SPEAKING);

    Color bg = (Color){26, 36, 58, 255};
    Color bd = C_CYAN;
    Color fg = WHITE;

    if (listening) {
        bg = (Color){74, 20, 32, 255};
        bd = C_RED;
        fg = WHITE;
    } else if (busy) {
        bg = (Color){40, 26, 72, 255};
        bd = C_VIOLET;
        fg = (Color){222, 204, 255, 255};
    } else if (speaking) {
        bg = (Color){64, 46, 18, 255};
        bd = C_AMBER;
        fg = WHITE;
    }

    /* Animated pulse halo while listening or speaking */
    if (listening) {
        float halo = r + 5.0f + snap->mic_level * 9.0f;
        DrawCircle(cx, cy, halo, Fade(C_RED, 0.22f));
    } else if (speaking) {
        float halo = r + 4.0f + snap->mic_level * 6.0f;
        DrawCircle(cx, cy, halo, Fade(C_AMBER, 0.18f));
    } else {
        DrawCircle(cx, cy, r + 3.0f, Fade(bd, 0.12f));
    }

    DrawCircle(cx, cy, r, bg);
    draw_smooth_arc((float)cx, (float)cy, r, 0.0f, 360.0f, listening ? 2.8f : 2.2f, 40, bd);

    /* Minimalist smooth rounded capsule outline (exact reference mic proportions!) */
    float sw = 3.2f;
    float cap_r = 7.2f;
    float cap_top = (float)(cy - 14);
    float cap_bot = (float)(cy - 2);
    if (listening) {
        /* Filled bright symmetric pill capsule while actively recording */
        Rectangle pill = {
            (float)cx - cap_r,
            cap_top - cap_r,
            cap_r * 2.0f,
            (cap_bot - cap_top) + cap_r * 2.0f,
        };
        DrawRectangleRounded(pill, 1.0f, 10, fg);
    } else {
        draw_smooth_arc((float)cx, cap_top, cap_r, 180.0f, 360.0f, sw, 12, fg);
        draw_smooth_arc((float)cx, cap_bot, cap_r, 0.0f,   180.0f, sw, 12, fg);
        draw_smooth_stroke((Vector2){(float)cx - cap_r, cap_top},
                           (Vector2){(float)cx - cap_r, cap_bot}, sw, fg);
        draw_smooth_stroke((Vector2){(float)cx + cap_r, cap_top},
                           (Vector2){(float)cx + cap_r, cap_bot}, sw, fg);
    }

    /* Smooth semicircular U-cradle arc around capsule + short clean stem (exact reference look!) */
    float cradle_r = 13.5f;
    draw_smooth_arc((float)cx, (float)(cy - 2), cradle_r, 0.0f, 180.0f, sw, 18, fg);
    draw_smooth_stroke((Vector2){(float)cx, (float)(cy - 2) + cradle_r},
                       (Vector2){(float)cx, (float)(cy - 2) + cradle_r + 7.5f}, sw, fg);
}

/* Circular TTS button: speaking side-profile face + sound-wave arcs (matching uploaded reference!) */
static void draw_tts_button(int cx, int cy, float r, bool on)
{
    Color bg = on ? (Color){22, 40, 86, 255} : C_CARD;
    Color bd = on ? C_CYAN : C_BORDER;
    Color fg = on ? WHITE : C_TEXT_OFF;

    if (on) {
        DrawCircle(cx, cy, r + 3.0f, Fade(C_CYAN, 0.14f));
    }
    DrawCircle(cx, cy, r, bg);
    draw_smooth_arc((float)cx, (float)cy, r, 0.0f, 360.0f, on ? 2.4f : 1.6f, 36, bd);

    /* Smooth side-profile speaking silhouette (forehead -> nose -> lips -> chin -> jaw) */
    float sw = 2.8f;
    float ox = (float)(cx - 10);
    float oy = (float)cy;
    const Vector2 prof[] = {
        {ox + 1.0f,  oy - 14.0f}, /* forehead */
        {ox + 4.5f,  oy - 9.0f},  /* nose bridge */
        {ox + 8.5f,  oy - 5.0f},  /* nose tip */
        {ox + 5.0f,  oy - 2.5f},  /* under nose */
        {ox + 6.5f,  oy + 0.5f},  /* upper lip */
        {ox + 3.0f,  oy + 3.0f},  /* speaking mouth opening */
        {ox + 5.5f,  oy + 5.8f},  /* lower lip */
        {ox + 3.5f,  oy + 11.5f}, /* chin */
        {ox - 1.5f,  oy + 14.0f}, /* jaw corner */
        {ox - 9.0f,  oy + 13.0f}, /* neck/jawline */
    };
    const int npts = (int)(sizeof(prof) / sizeof(prof[0]));
    for (int i = 0; i + 1 < npts; ++i) {
        draw_smooth_stroke(prof[i], prof[i + 1], sw, fg);
    }

    if (on) {
        /* Two curved speaking sound-wave arcs radiating from mouth (exact reference style!) */
        draw_smooth_arc(ox + 7.5f, oy + 2.5f, 10.5f, -44.0f, 44.0f, 2.7f, 10, C_CYAN);
        draw_smooth_arc(ox + 7.5f, oy + 2.5f, 17.5f, -46.0f, 46.0f, 2.7f, 12, WHITE);
    } else {
        /* Subtle OFF slash when TTS is muted */
        draw_smooth_stroke((Vector2){(float)(cx + 5), (float)(cy - 6)},
                           (Vector2){(float)(cx + 17), (float)(cy + 8)}, 2.5f, C_TEXT_OFF);
        draw_smooth_stroke((Vector2){(float)(cx + 17), (float)(cy - 6)},
                           (Vector2){(float)(cx + 5), (float)(cy + 8)}, 2.5f, C_TEXT_OFF);
    }
}

/* Smooth vector eye types modeled after classic yellow smiley badges */
typedef enum {
    SM_EYE_OVAL = 0,
    SM_EYE_BLINK,
    SM_EYE_WINK_L,    /* '<' wink */
    SM_EYE_STAR,      /* '★' 5-point star */
    SM_EYE_CHAR_R,    /* 'R' recording */
    SM_EYE_CHAR_Q,    /* 'Q' setup */
    SM_EYE_QMARK,     /* '?' thinking */
    SM_EYE_CAMERA,    /* crisp vector camera icon (ONLY when camera is active!) */
    SM_EYE_NOTE,      /* '♪' speaking */
    SM_EYE_SLEEPY,    /* '∪' peacefully closed sleeping eyelid */
    SM_EYE_HALF_SLEEP,/* half-droopy waking-up eye */
    SM_EYE_WORRIED_L, /* flustered left eye with slanted worried brow */
    SM_EYE_WORRIED_R, /* flustered right eye with slanted worried brow */
} smooth_eye_t;

static void draw_smooth_stroke(Vector2 a, Vector2 b, float thick, Color col)
{
    DrawLineEx(a, b, thick, col);
    DrawCircleV(a, thick * 0.5f, col);
    DrawCircleV(b, thick * 0.5f, col);
}

static void draw_smooth_arc(float cx, float cy, float r, float deg0, float deg1,
                            float thick, int segs, Color col)
{
    if (segs < 2) segs = 2;
    const float deg2rad = 3.14159265f / 180.0f;
    float a0 = deg0 * deg2rad;
    Vector2 prev = {cx + cosf(a0) * r, cy + sinf(a0) * r};
    DrawCircleV(prev, thick * 0.5f, col);
    for (int i = 1; i <= segs; ++i) {
        float a = (deg0 + (deg1 - deg0) * ((float)i / (float)segs)) * deg2rad;
        Vector2 cur = {cx + cosf(a) * r, cy + sinf(a) * r};
        DrawLineEx(prev, cur, thick, col);
        DrawCircleV(cur, thick * 0.5f, col);
        prev = cur;
    }
}

static void draw_smooth_star(float cx, float cy, float r_outer, float r_inner, Color col)
{
    const float deg2rad = 3.14159265f / 180.0f;
    Vector2 pts[10];
    for (int i = 0; i < 10; ++i) {
        float a = (-90.0f + (float)i * 36.0f) * deg2rad;
        float r = (i % 2 == 0) ? r_outer : r_inner;
        pts[i] = (Vector2){cx + cosf(a) * r, cy + sinf(a) * r};
    }
    Vector2 center = {cx, cy};
    for (int i = 0; i < 10; ++i) {
        DrawTriangle(center, pts[(i + 1) % 10], pts[i], col);
    }
}

static void draw_smooth_eye(smooth_eye_t eye, float cx, float cy, float s,
                            Color col, bool cam_flash)
{
    float sw = 5.4f * s;
    if (sw < 2.2f) sw = 2.2f;

    switch (eye) {
    case SM_EYE_OVAL:
        /* Iconic vertical black oval matching reference badge */
        DrawEllipseV((Vector2){cx, cy}, 10.5f * s, 21.0f * s, col);
        break;

    case SM_EYE_BLINK:
        draw_smooth_arc(cx, cy - 10.0f * s, 19.0f * s, 54.0f, 126.0f, sw, 10, col);
        break;

    case SM_EYE_WINK_L: {
        /* Crisp '<' wink from reference badge */
        Vector2 v  = {cx - 11.0f * s, cy};
        Vector2 t1 = {cx + 12.5f * s, cy - 15.5f * s};
        Vector2 b1 = {cx + 12.5f * s, cy + 15.5f * s};
        draw_smooth_stroke(t1, v, sw, col);
        draw_smooth_stroke(v, b1, sw, col);
        break;
    }

    case SM_EYE_STAR:
        draw_smooth_star(cx, cy, 20.5f * s, 8.6f * s, col);
        break;

    case SM_EYE_CHAR_R: {
        /* Clean geometric uppercase 'R' from reference badge */
        float lx = cx - 10.5f * s;
        float ty = cy - 18.5f * s;
        float my = cy + 0.5f * s;
        float by = cy + 18.5f * s;
        float bx = cx + 1.5f * s;
        draw_smooth_stroke((Vector2){lx, ty}, (Vector2){lx, by}, sw, col);
        draw_smooth_stroke((Vector2){lx, ty}, (Vector2){bx, ty}, sw, col);
        draw_smooth_stroke((Vector2){lx, my}, (Vector2){bx, my}, sw, col);
        draw_smooth_arc(bx, (ty + my) * 0.5f, (my - ty) * 0.5f, -90.0f, 90.0f, sw, 12, col);
        draw_smooth_stroke((Vector2){bx - 0.5f * s, my}, (Vector2){cx + 12.5f * s, by}, sw, col);
        break;
    }

    case SM_EYE_CHAR_Q:
        draw_smooth_arc(cx, cy - 1.5f * s, 14.5f * s, 0.0f, 360.0f, sw, 22, col);
        draw_smooth_stroke((Vector2){cx + 4.0f * s, cy + 5.0f * s},
                           (Vector2){cx + 15.5f * s, cy + 18.5f * s}, sw, col);
        break;

    case SM_EYE_QMARK:
        draw_smooth_arc(cx, cy - 8.5f * s, 9.5f * s, 195.0f, 430.0f, sw, 14, col);
        draw_smooth_stroke((Vector2){cx + 2.5f * s, cy + 0.5f * s},
                           (Vector2){cx, cy + 7.5f * s}, sw, col);
        DrawCircleV((Vector2){cx, cy + 17.5f * s}, sw * 0.62f, col);
        break;

    case SM_EYE_CAMERA: {
        /* Crisp smooth vector Camera icon when camera is actively shooting/recognizing */
        Rectangle top  = {cx - 7.5f * s, cy - 17.5f * s, 15.0f * s, 6.5f * s};
        Rectangle body = {cx - 18.5f * s, cy - 11.8f * s, 37.0f * s, 26.5f * s};
        DrawRectangleRounded(top, 0.42f, 4, col);
        DrawRectangleRounded(body, 0.28f, 6, col);
        Vector2 lc = {cx, cy + 1.4f * s};
        DrawCircleV(lc, 9.8f * s, C_SMILE_YEL);
        DrawCircleV(lc, 7.4f * s, col);
        DrawCircleV(lc, 4.4f * s, cam_flash ? C_GREEN : C_CYAN);
        DrawCircleV((Vector2){lc.x - 2.3f * s, lc.y - 2.1f * s}, 1.7f * s, WHITE);
        DrawCircleV((Vector2){cx + 12.8f * s, cy - 6.8f * s}, 2.2f * s,
                    cam_flash ? C_RED : C_AMBER);
        break;
    }

    case SM_EYE_NOTE:
        DrawEllipseV((Vector2){cx - 5.5f * s, cy + 12.5f * s}, 8.5f * s, 6.2f * s, col);
        draw_smooth_stroke((Vector2){cx + 2.0f * s, cy + 11.0f * s},
                           (Vector2){cx + 2.0f * s, cy - 17.5f * s}, sw * 0.88f, col);
        draw_smooth_stroke((Vector2){cx + 2.0f * s, cy - 17.5f * s},
                           (Vector2){cx + 14.5f * s, cy - 7.5f * s}, sw * 0.92f, col);
        draw_smooth_stroke((Vector2){cx + 14.5f * s, cy - 7.5f * s},
                           (Vector2){cx + 11.5f * s, cy - 1.5f * s}, sw * 0.72f, col);
        break;

    case SM_EYE_SLEEPY:
        /* Relaxed peaceful downward-curved sleeping eyelid */
        draw_smooth_arc(cx, cy - 5.0f * s, 16.5f * s, 26.0f, 154.0f, sw * 0.92f, 12, col);
        break;

    case SM_EYE_HALF_SLEEP:
        /* Heavy droopy half-open eye during a brief "꾸벅" wake twitch */
        DrawEllipseV((Vector2){cx, cy + 4.0f * s}, 10.0f * s, 9.5f * s, col);
        draw_smooth_stroke((Vector2){cx - 13.5f * s, cy - 3.0f * s},
                           (Vector2){cx + 13.5f * s, cy - 3.0f * s}, sw * 0.95f, col);
        break;

    case SM_EYE_WORRIED_L:
        /* Nervous oval eye + upward-slanted worried left brow ('/') */
        DrawEllipseV((Vector2){cx, cy + 4.0f * s}, 9.5f * s, 16.5f * s, col);
        draw_smooth_stroke((Vector2){cx - 14.0f * s, cy - 12.0f * s},
                           (Vector2){cx + 11.0f * s, cy - 22.0f * s}, sw * 0.85f, col);
        break;

    case SM_EYE_WORRIED_R:
        /* Slightly smaller awkward right eye + slanted worried right brow ('\') */
        DrawEllipseV((Vector2){cx, cy + 5.0f * s}, 8.2f * s, 14.0f * s, col);
        draw_smooth_stroke((Vector2){cx - 11.0f * s, cy - 22.0f * s},
                           (Vector2){cx + 14.0f * s, cy - 12.0f * s}, sw * 0.85f, col);
        break;
    }
}

/* Floating vector musical eighth-note (for bored whistling) */
static void draw_floating_note(float x, float y, float sc, Color col)
{
    float sw = 3.2f * sc;
    if (sw < 1.8f) sw = 1.8f;
    DrawEllipseV((Vector2){x - 4.0f * sc, y + 8.0f * sc}, 6.2f * sc, 4.6f * sc, col);
    draw_smooth_stroke((Vector2){x + 1.5f * sc, y + 7.0f * sc},
                       (Vector2){x + 1.5f * sc, y - 13.0f * sc}, sw, col);
    draw_smooth_stroke((Vector2){x + 1.5f * sc, y - 13.0f * sc},
                       (Vector2){x + 10.5f * sc, y - 6.0f * sc}, sw, col);
}

/* Floating vector 'Z' (for sleepy dozing) */
static void draw_floating_z(float x, float y, float sc, Color col)
{
    float w = 9.0f * sc;
    float h = 10.5f * sc;
    float sw = 3.6f * sc;
    if (sw < 1.8f) sw = 1.8f;
    Vector2 tl = {x - w, y - h};
    Vector2 tr = {x + w, y - h};
    Vector2 bl = {x - w, y + h};
    Vector2 br = {x + w, y + h};
    draw_smooth_stroke(tl, tr, sw, col);
    draw_smooth_stroke(tr, bl, sw, col);
    draw_smooth_stroke(bl, br, sw, col);
}

/* Glossy animated sky-blue sweat teardrop (for confused / flustered expression) */
static void draw_sweat_drop(float x, float y, float sc, float alpha)
{
    if (alpha <= 0.05f) return;
    float r = 9.2f * sc;
    float tip_y = y - r * 2.15f;
    Color outline = Fade(C_SMILE_DARK, alpha);
    Color fill    = Fade((Color){56, 214, 255, 255}, alpha);
    Color glint   = Fade(WHITE, alpha * 0.92f);

    /* Dark crisp teardrop outline */
    float ro = r + 2.4f * sc;
    DrawCircleV((Vector2){x, y}, ro, outline);
    DrawTriangle((Vector2){x, tip_y - 2.6f * sc},
                 (Vector2){x + ro * 0.96f, y - ro * 0.25f},
                 (Vector2){x - ro * 0.96f, y - ro * 0.25f}, outline);

    /* Vivid sky-cyan teardrop body */
    DrawCircleV((Vector2){x, y}, r, fill);
    DrawTriangle((Vector2){x, tip_y},
                 (Vector2){x + r * 0.94f, y - r * 0.22f},
                 (Vector2){x - r * 0.94f, y - r * 0.22f}, fill);

    /* Crisp white specular shine dot */
    DrawEllipseV((Vector2){x - r * 0.34f, y - r * 0.08f}, r * 0.22f, r * 0.36f, glint);
}

/* Smooth High-Resolution Vector Smiley Face Character (inspired by classic yellow badges) */
static void draw_smooth_smiley(const app_game_snapshot_t *snap, int cx, int cy, float radius)
{
    float s = radius / 86.0f;
    float t = (float)snap->tick * 0.10f;
    float amp = snap->mic_level;

    bool is_confused = (snap->status == AGENT_STATUS_ERROR) ||
                       (snap->mood == AGENT_MOOD_CONFUSED &&
                        (snap->status == AGENT_STATUS_IDLE ||
                         snap->status == AGENT_STATUS_SPEAKING ||
                         snap->status == AGENT_STATUS_THINKING));
    bool is_whistling = (snap->status == AGENT_STATUS_IDLE && snap->mood == AGENT_MOOD_WHISTLING);
    bool is_sleepy    = (snap->status == AGENT_STATUS_IDLE && snap->mood == AGENT_MOOD_SLEEPY);

    /* Sleepy "꾸벅꾸벅" nod cycle (5.0s = 150 ticks) */
    float sleep_phase = (float)(snap->tick % 150U) / 150.0f;
    bool sleep_peek = false;

    /* Vertical breathing / voice bounce / sleepy head-nod / nervous shiver */
    float bounce_x = 0.0f;
    float bounce_y = 0.0f;
    if (is_sleepy) {
        if (sleep_phase < 0.72f) {
            /* Slowly nodding forward/downward */
            float u = sleep_phase / 0.72f;
            bounce_y = (u * u) * 11.5f * s + sinf(t * 0.55f) * 1.4f * s;
        } else if (sleep_phase < 0.80f) {
            /* Cute sudden startle lift back up ("꾸벅!") */
            float u = (sleep_phase - 0.72f) / 0.08f;
            bounce_y = (11.5f - u * 13.5f) * s;
            sleep_peek = true;
        } else {
            /* Gently settling back down */
            float u = (sleep_phase - 0.80f) / 0.20f;
            bounce_y = (-2.0f + u * 2.0f) * s;
            sleep_peek = (sleep_phase < 0.85f);
        }
    } else if (is_confused) {
        /* Subtle awkward micro-tremor */
        bounce_x = sinf(t * 3.8f) * 1.6f * s;
        bounce_y = sinf(t * 1.1f) * 1.5f * s;
    } else if (snap->status == AGENT_STATUS_SPEAKING) {
        bounce_y = -(1.5f + 4.5f * amp) * fabsf(sinf(t * 2.2f)) * s;
    } else if (snap->status == AGENT_STATUS_LISTENING) {
        bounce_y = -(1.0f + 3.2f * amp) * s;
    } else if (is_whistling) {
        /* Playful rhythmic whistle sway */
        bounce_x = sinf(t * 0.75f) * 3.0f * s;
        bounce_y = fabsf(sinf(t * 1.5f)) * (-3.2f * s);
    } else {
        bounce_y = sinf(t * 0.6f) * 2.2f * s;
    }

    float fcx = (float)cx + bounce_x;
    float fcy = (float)cy + bounce_y;

    /* Soft ambient warm glow behind badge */
    DrawCircleV((Vector2){fcx, fcy}, radius * 1.11f, Fade(C_SMILE_YEL, is_sleepy ? 0.05f : 0.09f));

    /* Outer bold black ring + vibrant warm yellow face disc (matching reference badge) */
    DrawCircleV((Vector2){fcx, fcy}, radius, C_SMILE_DARK);
    DrawCircleV((Vector2){fcx, fcy}, radius * 0.905f, C_SMILE_YEL);

    /* Choose Left & Right smooth eye shapes per agent state & mood.
     * Camera eye appears ONLY when the camera is actually turned on (capturing/recognizing)! */
    smooth_eye_t left_eye = SM_EYE_OVAL;
    smooth_eye_t right_eye = SM_EYE_OVAL;
    Color left_col = C_SMILE_DARK;
    Color right_col = C_SMILE_DARK;
    bool blink_closed = (snap->blink >= 0.65f);
    bool cam_flash = ((snap->tick / 6U) % 2U == 0U);
    int mouth_mode = 0; /* 0=smile, 1=talking D, 2=thinking wave, 3=flustered squiggle, 4=whistle, 5=sleepy */

    uint32_t idle_cycle = (snap->tick / 150U) % 5U;

    if (snap->status == AGENT_STATUS_NEEDS_TOKEN) {
        left_eye = SM_EYE_CHAR_Q;
        right_eye = SM_EYE_CHAR_R;
        mouth_mode = 0;
    } else if (snap->status == AGENT_STATUS_LISTENING) {
        /* Classic reference look: Oval + pulsing 'R' (Recording) */
        left_eye = blink_closed ? SM_EYE_BLINK : SM_EYE_OVAL;
        right_eye = SM_EYE_CHAR_R;
        right_col = ((snap->tick / 8U) % 2U == 0U) ? C_RED : C_SMILE_DARK;
        mouth_mode = (amp > 0.24f) ? 1 : 0;
    } else if (snap->status == AGENT_STATUS_TRANSCRIBING || snap->status == AGENT_STATUS_THINKING) {
        if (snap->attached_photo) {
            /* Camera is actively capturing or recognizing the scene -> Left eye becomes CAMERA! */
            left_eye = SM_EYE_CAMERA;
            right_eye = ((snap->tick / 12U) % 2U == 0U) ? SM_EYE_STAR : SM_EYE_QMARK;
            right_col = C_VIOLET;
            mouth_mode = 2;
        } else if (is_confused) {
            left_eye = SM_EYE_WORRIED_L;
            right_eye = SM_EYE_QMARK;
            mouth_mode = 3;
        } else {
            left_eye = SM_EYE_QMARK;
            right_eye = blink_closed ? SM_EYE_BLINK : SM_EYE_OVAL;
            mouth_mode = 2;
        }
    } else if (is_confused) {
        /* Flustered / couldn't understand / error -> worried brows + nervous squiggle + sweat! */
        left_eye = SM_EYE_WORRIED_L;
        right_eye = SM_EYE_WORRIED_R;
        mouth_mode = (snap->status == AGENT_STATUS_SPEAKING && amp > 0.28f) ? 1 : 3;
    } else if (snap->status == AGENT_STATUS_SPEAKING) {
        left_eye = SM_EYE_STAR;
        right_eye = blink_closed ? SM_EYE_WINK_L : SM_EYE_NOTE;
        right_col = blink_closed ? C_SMILE_DARK : C_CYAN;
        mouth_mode = 1;
    } else if (is_sleepy) {
        /* Dozing off: peaceful closed eyelids (brief half-sleep peek during nod jerk) */
        left_eye = sleep_peek ? SM_EYE_HALF_SLEEP : SM_EYE_SLEEPY;
        right_eye = sleep_peek ? SM_EYE_HALF_SLEEP : SM_EYE_SLEEPY;
        mouth_mode = 5;
    } else if (is_whistling) {
        /* Bored whistling: playful glancing eyes + occasional relaxed wink */
        left_eye = blink_closed ? SM_EYE_BLINK : SM_EYE_OVAL;
        right_eye = blink_closed ? SM_EYE_WINK_L : SM_EYE_OVAL;
        mouth_mode = 4;
    } else {
        /* IDLE awake: classic yellow smiley (occasional ★ eye or '<' wink, never camera eye!) */
        if (idle_cycle == 2U) {
            left_eye = SM_EYE_STAR;
            right_eye = blink_closed ? SM_EYE_BLINK : SM_EYE_OVAL;
        } else if (blink_closed) {
            bool do_wink = ((snap->tick / 90U) % 2U == 0U);
            left_eye = do_wink ? SM_EYE_OVAL : SM_EYE_BLINK;
            right_eye = do_wink ? SM_EYE_WINK_L : SM_EYE_BLINK;
        }
        mouth_mode = 0;
    }

    /* Smooth sub-pixel IMU tilt gaze offset (modulated by mood) */
    float gaze_dx = snap->gaze_x * (radius * 0.11f);
    float gaze_dy = snap->gaze_y * (radius * 0.08f);
    if (snap->status == AGENT_STATUS_THINKING || snap->status == AGENT_STATUS_TRANSCRIBING) {
        gaze_dx = sinf(t * 0.9f) * (radius * 0.08f);
        gaze_dy = -radius * 0.05f;
    } else if (is_whistling) {
        /* Playfully looking up and to the side while whistling */
        gaze_dx = radius * (0.09f + 0.05f * sinf(t * 0.5f));
        gaze_dy = -radius * 0.07f;
    } else if (is_sleepy) {
        gaze_dx = 0.0f;
        gaze_dy = radius * 0.06f;
    } else if (is_confused) {
        /* Nervous sideways glance */
        gaze_dx = sinf(t * 0.8f) * (radius * 0.07f);
        gaze_dy = radius * 0.02f;
    }

    float le_x = fcx - radius * 0.27f + gaze_dx;
    float re_x = fcx + radius * 0.27f + gaze_dx;
    float eye_y = fcy - radius * 0.17f + gaze_dy;

    draw_smooth_eye(left_eye, le_x, eye_y, s, left_col, cam_flash);
    draw_smooth_eye(right_eye, re_x, eye_y, s, right_col, cam_flash);

    /* Smooth expressive mouth */
    float mouth_sw = radius * 0.068f;
    if (mouth_sw < 2.6f) mouth_sw = 2.6f;

    if (mouth_mode == 0) {
        /* Iconic wide yellow-smiley arc + perpendicular upturned corner ticks */
        float my = fcy + radius * 0.03f;
        float mr = radius * 0.56f;
        draw_smooth_arc(fcx, my, mr, 26.0f, 154.0f, mouth_sw, 26, C_SMILE_DARK);

        const float deg2rad = 3.14159265f / 180.0f;
        float tick_len = radius * 0.145f;
        float tick_sw = mouth_sw * 0.88f;
        float ra = 26.0f * deg2rad;
        float rcx = fcx + cosf(ra) * mr;
        float rcy = my + sinf(ra) * mr;
        float rnx = cosf(ra) * tick_len * 0.5f;
        float rny = sinf(ra) * tick_len * 0.5f;
        draw_smooth_stroke((Vector2){rcx - rnx, rcy - rny},
                           (Vector2){rcx + rnx, rcy + rny}, tick_sw, C_SMILE_DARK);
        float la = 154.0f * deg2rad;
        float lcx = fcx + cosf(la) * mr;
        float lcy = my + sinf(la) * mr;
        float lnx = cosf(la) * tick_len * 0.5f;
        float lny = sinf(la) * tick_len * 0.5f;
        draw_smooth_stroke((Vector2){lcx - lnx, lcy - lny},
                           (Vector2){lcx + lnx, lcy + lny}, tick_sw, C_SMILE_DARK);
    } else if (mouth_mode == 1) {
        /* Smooth animated open talking smile (D-shape) pulsing with voice amplitude */
        float open_h = radius * (0.17f + 0.17f * amp);
        float mw = radius * 0.44f;
        float top_y = fcy + radius * 0.24f;
        Vector2 top_c = {fcx, top_y};
        const int segs = 20;
        const float pi = 3.14159265f;
        for (int i = 0; i < segs; ++i) {
            float a0 = pi * ((float)i / (float)segs);
            float a1 = pi * ((float)(i + 1) / (float)segs);
            Vector2 p0 = {fcx + cosf(a0) * mw, top_y + sinf(a0) * open_h};
            Vector2 p1 = {fcx + cosf(a1) * mw, top_y + sinf(a1) * open_h};
            DrawTriangle(top_c, p1, p0, C_SMILE_DARK);
        }
        draw_smooth_stroke((Vector2){fcx - mw, top_y}, (Vector2){fcx + mw, top_y},
                           mouth_sw * 0.72f, C_SMILE_DARK);
        if (open_h > radius * 0.21f) {
            DrawEllipseV((Vector2){fcx, top_y + open_h * 0.68f},
                         mw * 0.42f, open_h * 0.28f, C_RED);
        }
    } else if (mouth_mode == 2) {
        /* Smooth animated pondering sine wave */
        const int segs = 18;
        float mw = radius * 0.34f;
        float my = fcy + radius * 0.37f;
        Vector2 prev = {0};
        for (int i = 0; i <= segs; ++i) {
            float u = (float)i / (float)segs;
            float px = fcx - mw + (2.0f * mw) * u;
            float py = my + sinf(u * 9.4247f + t * 1.8f) * (radius * 0.048f);
            Vector2 cur = {px, py};
            if (i > 0) DrawLineEx(prev, cur, mouth_sw * 0.85f, C_SMILE_DARK);
            DrawCircleV(cur, mouth_sw * 0.42f, C_SMILE_DARK);
            prev = cur;
        }
    } else if (mouth_mode == 3) {
        /* Nervous flustered wavy squiggle mouth ('~﹏~') */
        const int segs = 22;
        float mw = radius * 0.36f;
        float my = fcy + radius * 0.39f;
        Vector2 prev = {0};
        for (int i = 0; i <= segs; ++i) {
            float u = (float)i / (float)segs;
            float px = fcx - mw + (2.0f * mw) * u;
            float py = my + sinf(u * 15.708f + t * 2.2f) * (radius * 0.052f);
            Vector2 cur = {px, py};
            if (i > 0) DrawLineEx(prev, cur, mouth_sw * 0.82f, C_SMILE_DARK);
            DrawCircleV(cur, mouth_sw * 0.41f, C_SMILE_DARK);
            prev = cur;
        }
    } else if (mouth_mode == 4) {
        /* Cute round puckered whistling 'o' mouth slightly to the right */
        float wx = fcx + radius * 0.16f;
        float wy = fcy + radius * 0.34f;
        float wr = radius * (0.095f + 0.018f * sinf(t * 2.2f));
        DrawCircleV((Vector2){wx, wy}, wr, C_SMILE_DARK);
        DrawCircleV((Vector2){wx, wy}, wr * 0.42f, C_SMILE_YEL);
    } else {
        /* Sleepy slow-breathing round 'o' mouth + translucent sleep bubble! */
        float breath = 0.5f + 0.5f * sinf(t * 0.55f);
        float mx = fcx;
        float my = fcy + radius * 0.35f;
        DrawEllipseV((Vector2){mx, my},
                     radius * (0.085f + 0.025f * breath),
                     radius * (0.105f + 0.035f * breath),
                     C_SMILE_DARK);
        /* Cute translucent pale-cyan sleep bubble expanding on exhale */
        float br = radius * (0.11f + 0.11f * breath);
        Vector2 bc = {mx + radius * 0.15f + br * 0.5f, my + radius * 0.04f};
        DrawCircleV(bc, br, Fade(C_CYAN, 0.28f));
        DrawCircleLines((int)bc.x, (int)bc.y, br, Fade(C_TEXT, 0.65f));
        DrawCircleV((Vector2){bc.x - br * 0.32f, bc.y - br * 0.32f}, br * 0.20f, Fade(WHITE, 0.80f));
    }

    /* Animated atmospheric props: Sweat drop / Floating Musical Notes / Floating Zzz */
    if (is_confused) {
        /* Glossy blue sweat drop trickling smoothly down right temple */
        float drop_u = fmodf((float)snap->tick * 0.022f, 1.0f);
        float drop_x = fcx + radius * 0.56f;
        float drop_y = fcy - radius * 0.42f + drop_u * (radius * 0.42f);
        float drop_alpha = (drop_u < 0.15f) ? (drop_u / 0.15f)
                         : ((drop_u > 0.80f) ? ((1.0f - drop_u) / 0.20f) : 1.0f);
        draw_sweat_drop(drop_x, drop_y, s * 1.05f, drop_alpha);
    } else if (is_whistling) {
        /* Two floating musical notes drifting up-right from the whistling mouth */
        for (int i = 0; i < 2; ++i) {
            float u = fmodf((float)snap->tick * 0.016f + (float)i * 0.5f, 1.0f);
            float alpha = (u < 0.15f) ? (u / 0.15f)
                        : ((u > 0.72f) ? ((1.0f - u) / 0.28f) : 1.0f);
            float nx = fcx + radius * (0.45f + u * 0.82f);
            float ny = fcy + radius * (0.28f - u * 0.86f) + sinf(u * 9.0f + (float)i * 2.0f) * (7.0f * s);
            Color ncol = (i == 0) ? Fade(C_CYAN, alpha) : Fade(C_TEXT, alpha * 0.90f);
            draw_floating_note(nx, ny, s * (0.78f + 0.28f * u), ncol);
        }
    } else if (is_sleepy) {
        /* Three staggered floating 'Z' letters rising up-right from the sleeping head */
        for (int i = 0; i < 3; ++i) {
            float u = fmodf((float)snap->tick * 0.011f + (float)i * 0.333f, 1.0f);
            float alpha = (u < 0.15f) ? (u / 0.15f)
                        : ((u > 0.75f) ? ((1.0f - u) / 0.25f) : 1.0f);
            float zx = fcx + radius * (0.58f + u * 0.62f) + sinf(u * 5.0f) * (4.0f * s);
            float zy = fcy - radius * (0.32f + u * 0.76f);
            float zsc = s * (0.58f + 0.55f * u);
            Color zcol = (i % 2 == 0) ? Fade(C_CYAN, alpha * 0.90f) : Fade(C_VIOLET, alpha * 0.90f);
            draw_floating_z(zx, zy, zsc, zcol);
        }
    }
}

static void render_main_screen(const app_game_snapshot_t *snap, int width, int height,
                               int32_t *out_max_scroll)
{
    (void)height;
    if (out_max_scroll) *out_max_scroll = 0;

#ifndef RAYLIB_LITE_GAME_NATIVE
    if (snap->attached_photo) {
        ensure_sim_mock_thumb();
    }
#endif

    /* 1) Top Bar (R60 corner-safe: x=66..414, y=16..54) */
    Rectangle model_pill = {66.0f, 16.0f, 216.0f, 38.0f};
    DrawRectangleRounded(model_pill, 0.45f, 6, C_CARD);
    DrawRectangleRoundedLines(model_pill, 0.45f, 6, C_BORDER);

    Color net_dot = snap->wifi_connected ? (snap->has_api_key ? C_GREEN : C_AMBER) : C_RED;
    DrawCircle(84, 35, 5.0f, net_dot);

    char header_buf[80];
    snprintf(header_buf, sizeof(header_buf), "%s · %s",
             snap->model, agent_reasoning_name(snap->reasoning));
    kr_draw_text(header_buf, 96, 27, 1, C_TEXT);
    kr_draw_text("v", 266, 27, 1, C_TEXT_DIM);

    /* Top-right '새 대화' / 'NEW' button */
    draw_button(288, 16, 72, 38,
                snap->language == AGENT_LANG_EN ? "NEW" : "새 대화",
                C_CARD, C_BORDER, C_TEXT_DIM, 1);

    /* Top-right 3-vertical-dots (⋮) Settings Menu button */
    Rectangle menu_btn = {366.0f, 16.0f, 48.0f, 38.0f};
    Color menu_bd = snap->has_api_key ? C_BORDER : C_AMBER;
    Color menu_dot = snap->has_api_key ? C_CYAN : C_AMBER;
    DrawRectangleRounded(menu_btn, 0.45f, 6, C_CARD);
    DrawRectangleRoundedLines(menu_btn, 0.45f, 6, menu_bd);
    DrawCircle(390, 26, 2.8f, menu_dot);
    DrawCircle(390, 35, 2.8f, menu_dot);
    DrawCircle(390, 44, 2.8f, menu_dot);

    /* 2) Center Content Area (y=64..376) */
    bool show_transcript = (snap->reply_text[0] != '\0') &&
                           (snap->status == AGENT_STATUS_IDLE ||
                            snap->status == AGENT_STATUS_SPEAKING ||
                            snap->status == AGENT_STATUS_ERROR);

    if (!show_transcript) {
        bool show_live_photo = snap->attached_photo && s_thumb_valid &&
                               (snap->status == AGENT_STATUS_TRANSCRIBING ||
                                snap->status == AGENT_STATUS_THINKING);

        if (show_live_photo) {
            /* Side-by-side: Camera-Eye Smooth Smiley (left) + Captured Scene Photo (right)! */
            draw_smooth_smiley(snap, 134, 174, 72.0f);
            draw_photo_thumb(240, 86, 2, C_GREEN);

            kr_draw_text_centered(
                (snap->status == AGENT_STATUS_THINKING)
                    ? (snap->language == AGENT_LANG_EN ? "Analyzing scene..." : "인식한 장면과 함께 생각 중...")
                    : (snap->language == AGENT_LANG_EN ? "Photo ready · Transcribing..." : "장면 촬영 완료 · 음성 인식 중..."),
                width / 2, 272, 1, C_GREEN);

            if (snap->user_text[0] != '\0') {
                Rectangle qbox = {44.0f, 298.0f, 392.0f, 66.0f};
                DrawRectangleRounded(qbox, 0.20f, 6, C_CARD_DARK);
                DrawRectangleRoundedLines(qbox, 0.20f, 6, Fade(C_BORDER, 0.6f));
                kr_draw_wrapped_text(snap->user_text, 56, 308, 368, 48, 0, 1, 4, C_TEXT);
            }
        } else {
            if (snap->cam_enabled) {
                Rectangle cam_badge = {166.0f, 66.0f, 148.0f, 26.0f};
                DrawRectangleRounded(cam_badge, 0.45f, 6, Fade(C_GREEN, 0.16f));
                DrawRectangleRoundedLines(cam_badge, 0.45f, 6, C_GREEN);
                DrawCircle(184, 79, 4.0f, C_GREEN);
                kr_draw_text("CAM VISION ON", 196, 71, 1, C_GREEN);
            }

            draw_smooth_smiley(snap, width / 2, 192, 86.0f);
            bool en = (snap->language == AGENT_LANG_EN);
            const char *status_lbl = agent_status_label(snap->status, snap->language);
            Color status_col = C_TEXT;
            if (snap->status == AGENT_STATUS_TRANSCRIBING && snap->attached_photo) {
                status_lbl = en ? "Capturing photo · Transcribing..." : "카메라 촬영 · 음성 인식 중...";
                status_col = C_GREEN;
            } else if (snap->status == AGENT_STATUS_IDLE && snap->mood == AGENT_MOOD_WHISTLING) {
                status_lbl = en ? "Bored... whistling" : "심심해요... 휘파람 부는 중";
                status_col = C_CYAN;
            } else if (snap->status == AGENT_STATUS_IDLE && snap->mood == AGENT_MOOD_SLEEPY) {
                status_lbl = en ? "Dozing off... zZZ" : "꾸벅꾸벅... 조는 중 zZZ";
                status_col = C_VIOLET;
            } else if (snap->status == AGENT_STATUS_ERROR || snap->mood == AGENT_MOOD_CONFUSED) {
                status_lbl = en ? "Hmm... didn't quite get that" : "음... 잘 이해가 안 됐어요";
                status_col = C_AMBER;
            }
            kr_draw_text_centered(status_lbl, width / 2, 294, 1, status_col);

            if (snap->status == AGENT_STATUS_LISTENING) {
                char rec_buf[48];
                float sec = (float)snap->record_ticks / 30.0f;
                snprintf(rec_buf, sizeof(rec_buf), "%.1fs  (%s)",
                         (double)sec,
                         snap->tap_to_talk_active
                             ? (en ? "tap to send" : "탭하여 전송")
                             : (en ? "release to send" : "떼면 전송"));
                kr_draw_text_centered(rec_buf, width / 2, 322, 1, C_GREEN);
            } else if (snap->status == AGENT_STATUS_THINKING && snap->user_text[0] != '\0') {
                Rectangle qbox = {44.0f, 320.0f, 392.0f, 48.0f};
                DrawRectangleRounded(qbox, 0.25f, 6, C_CARD_DARK);
                kr_draw_wrapped_text(snap->user_text, 56, 328, 368, 34, 0, 1, 2, C_TEXT_DIM);
            } else if (snap->status == AGENT_STATUS_NEEDS_TOKEN) {
                draw_button(142, 324, 196, 42, en ? "Open SETUP" : "SETUP 설정하기",
                            Fade(C_AMBER, 0.18f), C_AMBER, C_AMBER, 1);
            } else if (snap->status == AGENT_STATUS_ERROR && snap->error_text[0] != '\0') {
                kr_draw_wrapped_text(snap->error_text, 48, 322, 384, 50, 0, 1, 4, C_RED);
            } else {
                kr_draw_text_centered(
                    en ? "Hold: push-to-talk · Tap: toggle mic"
                       : "길게: 누르고 말하기 · 짧게: 탭 녹음",
                    width / 2, 324, 1, C_TEXT_DIM);
            }
        }
    } else {
        /* Scrollable Q&A Card View (with animated Speaking Eyes when answering, or 88x88 scene photo) */
        bool has_photo_card = snap->attached_photo && s_thumb_valid;
        int card_y = 66;

        bool show_compact_smiley = (snap->status == AGENT_STATUS_SPEAKING) ||
                                   (snap->status == AGENT_STATUS_ERROR) ||
                                   (snap->mood != AGENT_MOOD_NORMAL);

        if (show_compact_smiley) {
            /* Expressive Smooth Smiley right above the answer card (Speaking / Sweating / Whistling / Sleepy!) */
            int eyes_cx = has_photo_card ? 290 : (width / 2);
            if (has_photo_card) {
                draw_photo_thumb(40, 66, 1, C_GREEN);
            }
            draw_smooth_smiley(snap, eyes_cx, 110, 38.0f);
            card_y = 162;
        } else if (has_photo_card) {
            Rectangle ucard = {32.0f, 64.0f, 416.0f, 98.0f};
            DrawRectangleRounded(ucard, 0.16f, 6, C_CARD_DARK);
            DrawRectangleRoundedLines(ucard, 0.16f, 6, Fade(C_GREEN, 0.65f));

            /* Left: actual captured 88x88 scene thumbnail */
            draw_photo_thumb(38, 69, 1, C_GREEN);

            /* Right: label + user question */
            DrawCircle(142, 78, 3.5f, C_GREEN);
            kr_draw_text(snap->language == AGENT_LANG_EN ? "Captured Scene" : "인식 장면",
                         150, 70, 1, C_GREEN);
            if (snap->user_text[0] != '\0') {
                kr_draw_wrapped_text(snap->user_text, 136, 92, 302, 64, 0, 1, 4, C_TEXT_DIM);
            }
            card_y = 168;
        } else if (snap->user_text[0] != '\0') {
            Rectangle ucard = {32.0f, 66.0f, 416.0f, 46.0f};
            DrawRectangleRounded(ucard, 0.24f, 6, C_CARD_DARK);
            DrawRectangleRoundedLines(ucard, 0.24f, 6, Fade(C_BORDER, 0.7f));
            kr_draw_wrapped_text(snap->user_text, 44, 74, 392, 32, 0, 1, 2, C_TEXT_DIM);
            card_y = 120;
        }

        /* Assistant reply card with scrolling */
        int card_h = 366 - card_y;
        Rectangle acard = {32.0f, (float)card_y, 416.0f, (float)card_h};
        Color border_col = (snap->status == AGENT_STATUS_SPEAKING)
                               ? C_CYAN
                               : (snap->status == AGENT_STATUS_ERROR ? C_RED : C_BORDER);
        DrawRectangleRounded(acard, 0.14f, 6, C_CARD);
        DrawRectangleRoundedLines(acard, 0.14f, 6, border_col);

        int text_top = card_y + 30;
        if (snap->status == AGENT_STATUS_SPEAKING) {
            DrawCircle(48, card_y + 16, 4.0f, C_CYAN);
            kr_draw_text(snap->language == AGENT_LANG_EN
                             ? "Speaking · tap to stop"
                             : "음성 답변 중 · 탭하여 중단",
                         60, card_y + 8, 1, C_CYAN);
        } else if (snap->status == AGENT_STATUS_ERROR) {
            DrawCircle(48, card_y + 16, 4.0f, C_RED);
            kr_draw_wrapped_text(snap->error_text[0] ? snap->error_text
                                                     : (snap->language == AGENT_LANG_EN ? "Error" : "오류 발생"),
                                 60, card_y + 8, 372, 18, 0, 1, 0, C_RED);
        } else {
            DrawCircle(48, card_y + 16, 4.0f, C_VIOLET);
            char turn_lbl[48];
            snprintf(turn_lbl, sizeof(turn_lbl), "Mo Agent · Turn %u", (unsigned)snap->turn_count);
            kr_draw_text(turn_lbl, 60, card_y + 8, 1, C_TEXT_DIM);
        }
        if (snap->used_web_search && snap->status != AGENT_STATUS_ERROR) {
            Rectangle wb = {388.0f, (float)(card_y + 5), 48.0f, 19.0f};
            DrawRectangleRounded(wb, 0.45f, 4, Fade(C_CYAN, 0.20f));
            DrawRectangleRoundedLines(wb, 0.45f, 4, C_CYAN);
            kr_draw_text_centered("WEB", 412, card_y + 7, 1, C_CYAN);
        }
        DrawLine(44, card_y + 27, 434, card_y + 27, Fade(C_BORDER, 0.55f));

        int view_h = card_h - 38;
        int total_h = kr_draw_wrapped_text(snap->reply_text, 46, text_top + 4,
                                           380, view_h, snap->scroll_y, 1, 6, C_TEXT);
        int max_scroll = total_h - view_h;
        if (max_scroll < 0) max_scroll = 0;
        if (out_max_scroll) *out_max_scroll = max_scroll;

        if (max_scroll > 0) {
            int track_x = 438;
            int track_y = text_top + 6;
            int track_h = view_h - 12;
            DrawRectangle(track_x, track_y, 4, track_h, Fade(C_BORDER, 0.4f));
            int thumb_h = (track_h * view_h) / total_h;
            if (thumb_h < 22) thumb_h = 22;
            int thumb_y = track_y + ((track_h - thumb_h) * snap->scroll_y) / max_scroll;
            DrawRectangle(track_x, thumb_y, 4, thumb_h, C_CYAN);
        }
    }

    /* 3) Bottom 3-Button Circular Dock (R60-safe: CAM | MIC | TTS) */
    draw_camera_button(128, 418, 33.0f, snap->cam_enabled);
    draw_mic_button(240, 414, 40.0f, snap);
    draw_tts_button(352, 418, 33.0f, snap->tts_enabled);
}

/* Compact vector icons for extensible Settings Menu rows */
static void draw_menu_speaker_icon(int cx, int cy, bool muted, Color col)
{
    /* Speaker body + cone */
    DrawRectangle(cx - 11, cy - 4, 6, 8, col);
    DrawTriangle((Vector2){(float)(cx - 5), (float)(cy - 4)},
                 (Vector2){(float)(cx - 5), (float)(cy + 4)},
                 (Vector2){(float)(cx + 2), (float)(cy - 10)}, col);
    DrawTriangle((Vector2){(float)(cx - 5), (float)(cy + 4)},
                 (Vector2){(float)(cx + 2), (float)(cy + 10)},
                 (Vector2){(float)(cx + 2), (float)(cy - 10)}, col);
    if (muted) {
        draw_smooth_stroke((Vector2){(float)(cx + 5), (float)(cy - 5)},
                           (Vector2){(float)(cx + 13), (float)(cy + 5)}, 2.4f, C_RED);
        draw_smooth_stroke((Vector2){(float)(cx + 13), (float)(cy - 5)},
                           (Vector2){(float)(cx + 5), (float)(cy + 5)}, 2.4f, C_RED);
    } else {
        draw_smooth_arc((float)(cx + 2), (float)cy, 7.0f, -45.0f, 45.0f, 2.2f, 6, col);
        draw_smooth_arc((float)(cx + 2), (float)cy, 12.0f, -48.0f, 48.0f, 2.2f, 8, Fade(col, 0.7f));
    }
}

static void draw_menu_wifi_icon(int cx, int cy, Color col)
{
    DrawCircle(cx, cy + 8, 2.8f, col);
    draw_smooth_arc((float)cx, (float)(cy + 8), 8.0f, 225.0f, 315.0f, 2.4f, 8, col);
    draw_smooth_arc((float)cx, (float)(cy + 8), 14.0f, 225.0f, 315.0f, 2.4f, 10, Fade(col, 0.8f));
}

static void draw_menu_llm_icon(int cx, int cy, Color col)
{
    /* Crisp 5-point AI sparkle star */
    draw_smooth_star((float)cx, (float)cy, 12.0f, 4.8f, col);
}

static void draw_menu_globe_icon(int cx, int cy, Color col)
{
    DrawCircleLines(cx, cy, 11.5f, col);
    DrawEllipseLines(cx, cy, 5.5f, 11.5f, col);
    DrawLine(cx - 11, cy, cx + 11, cy, col);
    DrawLine(cx - 9, cy - 5, cx + 9, cy - 5, Fade(col, 0.7f));
    DrawLine(cx - 9, cy + 5, cx + 9, cy + 5, Fade(col, 0.7f));
}

static void draw_menu_search_icon(int cx, int cy, Color col)
{
    draw_smooth_arc((float)(cx - 2), (float)(cy - 2), 8.2f, 0.0f, 360.0f, 2.6f, 20, col);
    draw_smooth_stroke((Vector2){(float)(cx + 4), (float)(cy + 4)},
                       (Vector2){(float)(cx + 11), (float)(cy + 11)}, 3.0f, col);
}

static void render_menu_screen(const app_game_snapshot_t *snap, int width, int height)
{
    (void)height;
    bool en = (snap->language == AGENT_LANG_EN);
    kr_draw_text_centered(en ? "Settings" : "설정 메뉴", width / 2, 22, 1, C_TEXT);

    const int list_x = 36;
    const int list_y = 66;
    const int list_w = 408;
    const int list_h = 322;
    const int row_gap = 8;
    const int slider_x0 = 62;
    const int slider_x1 = 418;

    int count = 0;
    const agent_menu_item_t *items = agent_menu_items(&count);

    BeginScissorMode(0, list_y, width, list_h);
    int ry = list_y - (int)snap->menu_scroll_y;
    for (int i = 0; i < count; ++i) {
        int rh = (int)items[i].row_h;
        if (ry + rh >= list_y && ry <= list_y + list_h) {
            Rectangle card = {(float)list_x, (float)ry, (float)list_w, (float)rh};
            DrawRectangleRounded(card, 0.22f, 6, C_CARD);
            DrawRectangleRoundedLines(card, 0.22f, 6, C_BORDER);

            if (items[i].kind == AGENT_MENU_ITEM_SLIDER && items[i].id == AGENT_MENU_ID_VOLUME) {
                bool muted = (snap->volume == 0U);
                Color accent = muted ? C_TEXT_OFF : C_CYAN;
                draw_menu_speaker_icon(list_x + 28, ry + 24, muted, accent);
                kr_draw_text(en ? "Volume" : items[i].title, list_x + 54, ry + 16, 1, C_TEXT);

                char vbuf[20];
                if (muted) {
                    snprintf(vbuf, sizeof(vbuf), "%s", en ? "Muted" : "음소거");
                } else {
                    snprintf(vbuf, sizeof(vbuf), "%u%%", (unsigned)snap->volume);
                }
                int vw = kr_measure_text(vbuf, 1);
                kr_draw_text(vbuf, list_x + list_w - 22 - vw, ry + 16, 1,
                             muted ? C_RED : C_CYAN);

                /* Tactile inline horizontal slider bar */
                int sy = ry + 62;
                int span = slider_x1 - slider_x0;
                int knob_x = slider_x0 + (span * (int)snap->volume) / 100;
                Rectangle track = {(float)slider_x0, (float)(sy - 5), (float)span, 10.0f};
                DrawRectangleRounded(track, 0.9f, 4, C_CARD_DARK);
                DrawRectangleRoundedLines(track, 0.9f, 4, Fade(C_BORDER, 0.75f));

                if (knob_x > slider_x0 + 2) {
                    Rectangle fill = {(float)slider_x0, (float)(sy - 5),
                                      (float)(knob_x - slider_x0), 10.0f};
                    DrawRectangleRounded(fill, 0.9f, 4, accent);
                }
                /* Glowing thumb knob */
                DrawCircle(knob_x, sy, 14.0f, Fade(accent, 0.22f));
                DrawCircle(knob_x, sy, 10.5f, WHITE);
                DrawCircle(knob_x, sy, 7.0f, accent);
            } else if (items[i].kind == AGENT_MENU_ITEM_TOGGLE && items[i].id == AGENT_MENU_ID_LANG) {
                draw_menu_globe_icon(list_x + 28, ry + rh / 2, C_CYAN);
                kr_draw_text(en ? "Language" : items[i].title, list_x + 56, ry + 14, 1, C_TEXT);
                kr_draw_text(en ? "UI · Voice · AI" : "화면 · 음성 · AI",
                             list_x + 56, ry + 38, 1, C_TEXT_DIM);

                /* Inline segmented [한국어] [EN] pills */
                int py = ry + (rh - 38) / 2;
                draw_button(278, py, 74, 38, "한국어",
                            !en ? Fade(C_CYAN, 0.24f) : C_CARD_DARK,
                            !en ? C_CYAN : C_BORDER,
                            !en ? C_CYAN : C_TEXT_DIM, 1);
                draw_button(358, py, 70, 38, "EN",
                            en ? Fade(C_CYAN, 0.24f) : C_CARD_DARK,
                            en ? C_CYAN : C_BORDER,
                            en ? C_CYAN : C_TEXT_DIM, 1);
            } else if (items[i].kind == AGENT_MENU_ITEM_TOGGLE && items[i].id == AGENT_MENU_ID_WEB_SEARCH) {
                bool on = snap->web_search_enabled;
                draw_menu_search_icon(list_x + 28, ry + rh / 2, on ? C_GREEN : C_TEXT_OFF);
                kr_draw_text(en ? "Web Search" : items[i].title, list_x + 56, ry + 14, 1, C_TEXT);
                kr_draw_text(en ? "Live news & weather" : "실시간 뉴스 · 날씨",
                             list_x + 56, ry + 38, 1, C_TEXT_DIM);

                /* Inline segmented [ON] [OFF] pills */
                int py = ry + (rh - 38) / 2;
                draw_button(278, py, 74, 38, "ON",
                            on ? Fade(C_GREEN, 0.24f) : C_CARD_DARK,
                            on ? C_GREEN : C_BORDER,
                            on ? C_GREEN : C_TEXT_DIM, 1);
                draw_button(358, py, 70, 38, "OFF",
                            !on ? Fade(C_BORDER, 0.35f) : C_CARD_DARK,
                            !on ? C_TEXT_DIM : C_BORDER,
                            !on ? C_TEXT : C_TEXT_OFF, 1);
            } else {
                /* Action row with icon, title, live subtitle, and chevron '>' */
                const char *title = items[i].title;
                char sub[96] = "";
                Color ic_col = C_CYAN;
                if (items[i].id == AGENT_MENU_ID_WIFI) {
                    title = en ? "Wi-Fi Settings" : items[i].title;
                    ic_col = snap->wifi_connected ? C_GREEN : C_RED;
                    draw_menu_wifi_icon(list_x + 28, ry + rh / 2 - 2, ic_col);
                    if (snap->wifi_connected && snap->wifi_ssid[0]) {
                        snprintf(sub, sizeof(sub), "%s · %s",
                                 en ? "Connected" : "연결됨", snap->wifi_ssid);
                    } else {
                        snprintf(sub, sizeof(sub), "%s",
                                 en ? "Offline · Tap to setup" : "연결 안 됨 · 탭하여 설정");
                    }
                } else if (items[i].id == AGENT_MENU_ID_LLM) {
                    title = en ? "LLM Settings" : items[i].title;
                    ic_col = C_VIOLET;
                    draw_menu_llm_icon(list_x + 28, ry + rh / 2, ic_col);
                    snprintf(sub, sizeof(sub), "%s · %s%s",
                             snap->model, agent_reasoning_name(snap->reasoning),
                             snap->has_api_key ? "" : (en ? " (Key needed)" : " (토큰 필요)"));
                }

                kr_draw_text(title, list_x + 56, ry + 14, 1, C_TEXT);
                if (sub[0]) {
                    kr_draw_text(sub, list_x + 56, ry + 38, 1,
                                 (items[i].id == AGENT_MENU_ID_WIFI && !snap->wifi_connected)
                                     ? C_AMBER : C_TEXT_DIM);
                }
                kr_draw_text(">", list_x + list_w - 28, ry + (rh - 16) / 2, 1, C_TEXT_DIM);
            }
        }
        ry += rh + row_gap;
    }
    EndScissorMode();

    /* Automatic scrollbar when more items are appended to the menu registry */
    if (snap->menu_max_scroll_y > 0) {
        int total_h = list_h + (int)snap->menu_max_scroll_y;
        int track_x = width - 28;
        int track_y = list_y + 6;
        int track_h = list_h - 12;
        DrawRectangle(track_x, track_y, 4, track_h, Fade(C_BORDER, 0.4f));
        int thumb_h = (track_h * list_h) / total_h;
        if (thumb_h < 24) thumb_h = 24;
        int thumb_y = track_y + ((track_h - thumb_h) * (int)snap->menu_scroll_y) / (int)snap->menu_max_scroll_y;
        DrawRectangle(track_x, thumb_y, 4, thumb_h, C_CYAN);
    }

    draw_button(140, 402, 200, 50, en ? "Close" : "닫기", C_CARD, C_BORDER, C_TEXT, 1);
}

static void draw_wifi_profile_card(int y, const char *badge, const char *ssid,
                                   bool active, bool configured, bool en)
{
    Rectangle card = {40.0f, (float)y, 400.0f, 66.0f};
    Color bg = active ? Fade(C_GREEN, 0.16f) : C_CARD;
    Color bd = active ? C_GREEN : C_BORDER;
    DrawRectangleRounded(card, 0.24f, 6, bg);
    DrawRectangleRoundedLines(card, 0.24f, 6, bd);

    DrawCircle(62, y + 33, 5.0f, active ? C_GREEN : (configured ? C_TEXT_DIM : C_TEXT_OFF));
    kr_draw_text(badge, 78, y + 12, 1, active ? C_GREEN : C_TEXT_DIM);
    kr_draw_text(configured ? ssid : (en ? "Not set (add via QR Setup)" : "미등록 (QR 설정에서 추가)"),
                 78, y + 36, 1, configured ? C_TEXT : C_TEXT_OFF);

    if (configured) {
        const char *tag = active ? (en ? "Active" : "연결됨") : (en ? "Use >" : "전환 >");
        int tw = kr_measure_text(tag, 1);
        kr_draw_text(tag, 424 - tw, y + 25, 1, active ? C_GREEN : C_CYAN);
    }
}

static void render_wifi_screen(const app_game_snapshot_t *snap, int width, int height)
{
    (void)height;
    bool en = (snap->language == AGENT_LANG_EN);
    kr_draw_text_centered(en ? "Wi-Fi Settings" : "Wi-Fi 설정", width / 2, 22, 1, C_TEXT);

    /* Current connection status summary card */
    Rectangle st_card = {40.0f, 64.0f, 400.0f, 84.0f};
    Color st_col = snap->wifi_connected ? C_GREEN : C_AMBER;
    DrawRectangleRounded(st_card, 0.22f, 6, C_CARD_DARK);
    DrawRectangleRoundedLines(st_card, 0.22f, 6, Fade(st_col, 0.65f));

    DrawCircle(62, 92, 5.5f, st_col);
    char cur_buf[64];
    if (snap->wifi_connected && snap->wifi_ssid[0]) {
        snprintf(cur_buf, sizeof(cur_buf), "%s: %s",
                 en ? "Connected" : "현재 연결", snap->wifi_ssid);
    } else {
        snprintf(cur_buf, sizeof(cur_buf), "%s",
                 en ? "Searching for Wi-Fi..." : "Wi-Fi 연결 탐색 중...");
    }
    kr_draw_text(cur_buf, 78, 84, 1, C_TEXT);

    char ip_buf[64];
    if (snap->wifi_connected && snap->wifi_ip[0]) {
        snprintf(ip_buf, sizeof(ip_buf), "IP: %s  (%s)",
                 snap->wifi_ip, en ? "Auto-failover ON" : "자동 전환 활성");
    } else {
        snprintf(ip_buf, sizeof(ip_buf), "%s",
                 en ? "Retries primary 3x then switches backup"
                    : "기본 3회 재시도 후 보조 Wi-Fi 자동 전환");
    }
    kr_draw_text(ip_buf, 78, 114, 1, C_TEXT_DIM);

    /* Quick 1-tap Wi-Fi 1 / Wi-Fi 2 switch cards */
    bool w1_set = (snap->wifi1_ssid[0] != '\0');
    bool w2_set = (snap->wifi2_ssid[0] != '\0');
    bool w1_act = snap->wifi_connected && w1_set && (strcmp(snap->wifi_ssid, snap->wifi1_ssid) == 0);
    bool w2_act = snap->wifi_connected && w2_set && (strcmp(snap->wifi_ssid, snap->wifi2_ssid) == 0);

    draw_wifi_profile_card(170, en ? "Wi-Fi 1 (Primary · Home)" : "Wi-Fi 1 (기본 · 집)",
                           snap->wifi1_ssid, w1_act, w1_set, en);
    draw_wifi_profile_card(248, en ? "Wi-Fi 2 (Backup · Hotspot)" : "Wi-Fi 2 (보조 · 핫스팟)",
                           snap->wifi2_ssid, w2_act, w2_set, en);

    kr_draw_text_centered(
        en ? "Use Mobile QR Setup to edit SSIDs & passwords"
           : "새 Wi-Fi 추가·비밀번호 변경은 모바일 QR 설정 사용",
        width / 2, 338, 1, C_TEXT_DIM);

    draw_button(44, 390, 200, 54, en ? "Mobile QR Setup" : "모바일 QR 설정",
                Fade(C_AMBER, 0.16f), C_AMBER, C_AMBER, 1);
    draw_button(256, 390, 180, 54, en ? "Back" : "뒤로", C_CARD, C_BORDER, C_TEXT, 1);
}

static void render_setup_screen(const app_game_snapshot_t *snap, int width, int height)
{
    (void)height;
    bool en = (snap->language == AGENT_LANG_EN);
    kr_draw_text_centered(en ? "Mobile SETUP (Wi-Fi · Token)" : "모바일 SETUP (Wi-Fi · 토큰)",
                          width / 2, 18, 1, C_TEXT);

    ensure_qr_cached(snap->setup_url);
    int card_sz = 216;
    int card_x = (width - card_sz) / 2;
    int card_y = 48;
    Rectangle qcard = {(float)card_x, (float)card_y, (float)card_sz, (float)card_sz};
    DrawRectangleRounded(qcard, 0.08f, 6, WHITE);

    if (s_qr_cache.size > 0) {
        int quiet = 14;
        int inner = card_sz - quiet * 2;
        int cell = inner / s_qr_cache.size;
        if (cell < 4) cell = 4;
        int qr_px = cell * s_qr_cache.size;
        int ox = card_x + (card_sz - qr_px) / 2;
        int oy = card_y + (card_sz - qr_px) / 2;
        for (int y = 0; y < s_qr_cache.size; ++y) {
            for (int x = 0; x < s_qr_cache.size; ++x) {
                if (qr_get_module(&s_qr_cache, x, y)) {
                    DrawRectangle(ox + x * cell, oy + y * cell, cell, cell, BLACK);
                }
            }
        }
    }

    kr_draw_text_centered(snap->setup_url, width / 2, 276, 1, C_CYAN);

    Rectangle pin_box = {130.0f, 304.0f, 220.0f, 42.0f};
    DrawRectangleRounded(pin_box, 0.42f, 6, Fade(C_AMBER, 0.16f));
    DrawRectangleRoundedLines(pin_box, 0.42f, 6, C_AMBER);
    char pin_buf[32];
    snprintf(pin_buf, sizeof(pin_buf), "PIN   %s", snap->setup_pin);
    kr_draw_text_centered(pin_buf, width / 2, 317, 1, C_AMBER);

    kr_draw_text_centered(en ? "Scan to edit Wi-Fi, Token & Model"
                             : "스캔 후 Wi-Fi·토큰·모델 설정",
                          width / 2, 358, 1, C_TEXT_DIM);

    draw_button(140, 402, 200, 50, en ? "Close" : "닫기", C_CARD, C_BORDER, C_TEXT, 1);
}

static void render_quick_screen(const app_game_snapshot_t *snap, int width, int height)
{
    (void)height;
    bool en = (snap->language == AGENT_LANG_EN);
    kr_draw_text_centered(en ? "LLM Settings (Model · Reasoning)" : "LLM 설정 (모델 · 추론)",
                          width / 2, 22, 1, C_TEXT);
    kr_draw_text(en ? "Model" : "모델 선택", 48, 66, 1, C_TEXT_DIM);

    for (int i = 0; i < AGENT_MODEL_PRESET_COUNT; ++i) {
        const char *m = agent_model_preset(i);
        bool sel = (strcmp(snap->model, m) == 0);
        int col = i % 2;
        int row = i / 2;
        int bx = (i == 4) ? 136 : (48 + col * 196);
        int by = 92 + row * 54;
        int bw = (i == 4) ? 208 : 188;
        draw_button(bx, by, bw, 44, m,
                    sel ? Fade(C_CYAN, 0.22f) : C_CARD,
                    sel ? C_CYAN : C_BORDER,
                    sel ? C_CYAN : C_TEXT, 1);
    }

    kr_draw_text(en ? "Reasoning Effort" : "추론 강도 (Reasoning)", 48, 268, 1, C_TEXT_DIM);

    for (int r = 0; r < AGENT_REASON_COUNT; ++r) {
        bool sel = ((int)snap->reasoning == r);
        int rx = 44 + r * 99;
        draw_button(rx, 294, 93, 48, agent_reasoning_name((agent_reasoning_t)r),
                    sel ? Fade(C_VIOLET, 0.26f) : C_CARD,
                    sel ? C_VIOLET : C_BORDER,
                    sel ? C_VIOLET : C_TEXT, 1);
    }

    draw_button(48, 384, 180, 56, en ? "Mobile QR" : "모바일 QR",
                Fade(C_AMBER, 0.14f), C_AMBER, C_AMBER, 1);
    draw_button(248, 384, 184, 56, en ? "Done" : "완료",
                Fade(C_GREEN, 0.20f), C_GREEN, C_GREEN, 1);
}

void agent_view_render(const app_game_snapshot_t *snap, int width, int height,
                       int32_t *out_max_scroll)
{
    if (!snap) return;
    ClearBackground(C_BG);

    if (snap->screen == AGENT_SCREEN_MENU) {
        if (out_max_scroll) *out_max_scroll = 0;
        render_menu_screen(snap, width, height);
    } else if (snap->screen == AGENT_SCREEN_WIFI) {
        if (out_max_scroll) *out_max_scroll = 0;
        render_wifi_screen(snap, width, height);
    } else if (snap->screen == AGENT_SCREEN_SETUP) {
        if (out_max_scroll) *out_max_scroll = 0;
        render_setup_screen(snap, width, height);
    } else if (snap->screen == AGENT_SCREEN_QUICK) {
        if (out_max_scroll) *out_max_scroll = 0;
        render_quick_screen(snap, width, height);
    } else {
        render_main_screen(snap, width, height, out_max_scroll);
    }

    if (snap->paused) {
        DrawRectangle(0, 0, width, height, Fade(C_BG, 0.72f));
        draw_button(width / 2 - 92, height / 2 - 32, 184, 64, "PAUSED",
                    C_CARD, C_CYAN, C_CYAN, 1);
    }
}
