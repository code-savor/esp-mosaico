// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdio.h>
#include "private/viz_view.h"
#include "raylib_lite_raylib.h"
#include "raylib_lite_2d.h"

/* Isometric 3D dot-cube geometry tuned for 480x480 R60 rounded OLED */
#define ISO_HW         18  /* cube half-width (36 px total width) */
#define ISO_HH         10  /* top diamond half-height (20 px total height) */
#define ISO_SH         24  /* vertical wall height of one cube block */
#define ISO_STACK_STEP 25  /* vertical step per stacked block (1px crisp seam) */
#define ISO_COL_DX     32  /* diagonal X step between adjacent columns */
#define ISO_COL_DY     15  /* diagonal Y step between adjacent columns */
#define ISO_ORIGIN_X   64  /* column 0 center X */
#define ISO_ORIGIN_Y   266 /* column 0 base diamond center Y */

static const Color COL_BG_TOP    = {4, 7, 18, 255};
static const Color COL_OUTLINE   = {5, 7, 14, 255};
static const Color COL_HUD_BG    = {14, 20, 38, 255};
static const Color COL_HUD_TEXT  = {244, 248, 255, 255};

/* Vertical height gradient for VU METER theme (bottom c=0 lime -> mid yellow -> top c=7 red) */
static const Color s_vu_height_colors[VIZ_MAX_CUBES] = {
    {108, 236,  52, 255}, /* 0: Fresh Lime Green */
    {156, 244,  42, 255}, /* 1: Bright Lime */
    {208, 246,  34, 255}, /* 2: Lime-Yellow */
    {255, 234,  26, 255}, /* 3: Vivid Yellow */
    {255, 190,  22, 255}, /* 4: Golden Amber */
    {255, 132,  20, 255}, /* 5: Bright Orange */
    {255,  76,  28, 255}, /* 6: Red-Orange */
    {252,  32,  46, 255}, /* 7: Vivid Red (peak top) */
};

/* 5 curated 12-band neon palettes (multi-color themes flow cool-left -> warm-right) */
static const Color s_palettes[VIZ_THEME_COUNT][VIZ_BAND_COUNT] = {
    [VIZ_THEME_VU_METER] = {
        {108, 236,  52, 255}, {108, 236,  52, 255}, {108, 236,  52, 255}, {108, 236,  52, 255},
        {108, 236,  52, 255}, {108, 236,  52, 255}, {255, 234,  26, 255}, {108, 236,  52, 255},
        {108, 236,  52, 255}, {108, 236,  52, 255}, {108, 236,  52, 255}, {108, 236,  52, 255},
    },
    [VIZ_THEME_RAINBOW] = {
        { 58, 124, 255, 255}, /* 0: Electric Blue (coolest left) */
        { 38, 206, 255, 255}, /* 1: Neon Cyan */
        { 18, 208, 172, 255}, /* 2: Aqua Teal */
        { 24, 204, 102, 255}, /* 3: Emerald Green */
        { 56, 224,  52, 255}, /* 4: Arcade Green */
        {184, 250,  28, 255}, /* 5: Electric Lime */
        {255, 232,  26, 255}, /* 6: Neon Yellow */
        {255, 184,  22, 255}, /* 7: Golden Amber */
        {255, 124,  16, 255}, /* 8: Bright Orange */
        {255,  70,  30, 255}, /* 9: Red-Orange */
        {248,  38,  66, 255}, /* 10: Vivid Red */
        {255,  62, 162, 255}, /* 11: Hot Pink (warmest right) */
    },
    [VIZ_THEME_CYBERPUNK] = {
        { 88, 248, 255, 255}, /* 0: Ice Cyan (cool left) */
        { 36, 234, 242, 255},
        { 42, 202, 255, 255},
        { 74, 152, 255, 255},
        {112,  92, 255, 255},
        {148,  56, 255, 255},
        {196,  52, 248, 255},
        {240,  52, 222, 255},
        {255,  56, 178, 255},
        {255,  68, 138, 255},
        {255,  92, 108, 255},
        {255, 128, 120, 255}, /* 11: Warm Coral Neon (warm right) */
    },
    [VIZ_THEME_RETRO_GREEN] = {
        { 16, 138,  72, 255},
        { 20, 158,  78, 255},
        { 26, 178,  84, 255},
        { 34, 198,  88, 255},
        { 44, 218,  90, 255},
        { 62, 234,  92, 255},
        { 92, 246,  94, 255},
        {128, 252,  96, 255},
        {162, 255, 102, 255},
        {192, 255, 118, 255},
        {214, 255, 146, 255},
        {230, 255, 176, 255},
    },
    [VIZ_THEME_SUNSET] = {
        { 68,  84, 224, 255}, /* 0: Cool Twilight Indigo (left) */
        {116,  58, 206, 255},
        {164,  42, 164, 255},
        {210,  36, 118, 255},
        {242,  44,  86, 255},
        {255,  68,  66, 255},
        {255,  96,  48, 255},
        {255, 128,  34, 255},
        {255, 162,  28, 255},
        {255, 198,  38, 255},
        {255, 228,  72, 255},
        {255, 248, 156, 255}, /* 11: Warm Sun Gold (right) */
    },
};

static uint8_t clamp_u8(int v)
{
    if (v < 0) return 0U;
    if (v > 255) return 255U;
    return (uint8_t)v;
}

static Color scale_color(Color c, float mul, int add)
{
    return (Color){
        clamp_u8((int)((float)c.r * mul) + add),
        clamp_u8((int)((float)c.g * mul) + add),
        clamp_u8((int)((float)c.b * mul) + add),
        c.a,
    };
}

static void draw_thick_line(int x0, int y0, int x1, int y1, Color col)
{
    DrawLine(x0, y0, x1, y1, col);
    DrawLine(x0, y0 + 1, x1, y1 + 1, col);
}

static void draw_line_w(float x0, float y0, float x1, float y1, int w, Color col)
{
    int ix0 = (int)lroundf(x0);
    int iy0 = (int)lroundf(y0);
    int ix1 = (int)lroundf(x1);
    int iy1 = (int)lroundf(y1);
    DrawLine(ix0, iy0, ix1, iy1, col);
    if (w >= 2) {
        DrawLine(ix0 + 1, iy0, ix1 + 1, iy1, col);
        DrawLine(ix0, iy0 + 1, ix1, iy1 + 1, col);
    }
    if (w >= 3) {
        DrawLine(ix0 - 1, iy0, ix1 - 1, iy1, col);
        DrawLine(ix0, iy0 - 1, ix1, iy1 - 1, col);
    }
}

/* ==================== VINTAGE BACKLIT ANALOG VU METER ==================== */

typedef struct {
    Color dial_top;
    Color dial_mid;
    Color dial_bot;
    Color lamp_outer;
    Color lamp_mid;
    Color lamp_core;
    Color ink_dark;
    Color ink_red;
    Color ink_vu;
    Color needle;
    Color bezel_hi;
    Color bezel_lo;
    Color accent;
} vu_lamp_style_t;

static const vu_lamp_style_t s_vu_lamps[VIZ_VU_LAMP_COUNT] = {
    [VIZ_VU_LAMP_AMBER] = {
        /* Exact warm tungsten backlit amber matching uploaded reference photo */
        .dial_top   = {144, 118,  80, 255},
        .dial_mid   = {196, 166, 114, 255},
        .dial_bot   = {226, 192, 128, 255},
        .lamp_outer = {255, 190,  78, 255},
        .lamp_mid   = {255, 224, 132, 255},
        .lamp_core  = {255, 248, 210, 255},
        .ink_dark   = { 34,  24,  14, 255},
        .ink_red    = {204,  34,  24, 255},
        .ink_vu     = { 68,  28,  12, 255},
        .needle     = { 24,  18,  14, 255},
        .bezel_hi   = {164, 132,  92, 255},
        .bezel_lo   = { 72,  54,  36, 255},
        .accent     = {255, 196,  86, 255},
    },
    [VIZ_VU_LAMP_BLUE] = {
        /* Classic McIntosh Hi-Fi sapphire-cyan backlit meter */
        .dial_top   = { 14,  48,  92, 255},
        .dial_mid   = { 22,  92, 152, 255},
        .dial_bot   = { 44, 146, 206, 255},
        .lamp_outer = { 62, 196, 255, 255},
        .lamp_mid   = {146, 232, 255, 255},
        .lamp_core  = {230, 250, 255, 255},
        .ink_dark   = {228, 244, 255, 255},
        .ink_red    = {255,  64,  58, 255},
        .ink_vu     = {236, 248, 255, 255},
        .needle     = {246, 252, 255, 255},
        .bezel_hi   = { 96, 158, 204, 255},
        .bezel_lo   = { 28,  52,  76, 255},
        .accent     = { 78, 212, 255, 255},
    },
    [VIZ_VU_LAMP_IVORY] = {
        /* Crisp studio warm cream-ivory backlit meter */
        .dial_top   = {194, 184, 160, 255},
        .dial_mid   = {230, 222, 198, 255},
        .dial_bot   = {248, 240, 214, 255},
        .lamp_outer = {255, 226, 148, 255},
        .lamp_mid   = {255, 242, 198, 255},
        .lamp_core  = {255, 252, 236, 255},
        .ink_dark   = { 28,  24,  20, 255},
        .ink_red    = {214,  32,  26, 255},
        .ink_vu     = { 44,  34,  22, 255},
        .needle     = { 22,  18,  16, 255},
        .bezel_hi   = {186, 174, 148, 255},
        .bezel_lo   = { 86,  78,  64, 255},
        .accent     = {248, 224, 148, 255},
    },
};

static void draw_vu_arc_band(float px, float py, float r_inner, float r_outer,
                             float deg0, float deg1, int segs, Color col)
{
    const float deg2rad = 3.14159265f / 180.0f;
    for (int i = 0; i < segs; ++i) {
        float a0 = (deg0 + (deg1 - deg0) * ((float)i / (float)segs)) * deg2rad;
        float a1 = (deg0 + (deg1 - deg0) * ((float)(i + 1) / (float)segs)) * deg2rad;
        float s0 = sinf(a0), c0 = cosf(a0);
        float s1 = sinf(a1), c1 = cosf(a1);
        Vector2 p0i = {px + r_inner * s0, py - r_inner * c0};
        Vector2 p0o = {px + r_outer * s0, py - r_outer * c0};
        Vector2 p1i = {px + r_inner * s1, py - r_inner * c1};
        Vector2 p1o = {px + r_outer * s1, py - r_outer * c1};
        /* Strictly CCW in screen space (y down) */
        DrawTriangle(p0o, p0i, p1i, col);
        DrawTriangle(p0o, p1i, p1o, col);
    }
}

static void draw_vu_emblem(int cx, int cy, Color col)
{
    /* Clean vintage silkscreened "V U" glyph matching reference proportions */
    int vx = cx - 22;
    int ux = cx + 18;
    int top = cy - 16;
    int bot = cy + 16;

    /* Letter 'V' */
    draw_line_w((float)(vx - 12), (float)top, (float)vx, (float)bot, 3, col);
    draw_line_w((float)(vx + 12), (float)top, (float)vx, (float)bot, 3, col);

    /* Letter 'U' */
    int ul = ux - 10;
    int ur = ux + 10;
    int u_turn = bot - 9;
    draw_line_w((float)ul, (float)top, (float)ul, (float)u_turn, 3, col);
    draw_line_w((float)ur, (float)top, (float)ur, (float)u_turn, 3, col);
    draw_line_w((float)ul, (float)u_turn, (float)(ul + 4), (float)bot, 3, col);
    draw_line_w((float)(ul + 4), (float)bot, (float)(ur - 4), (float)bot, 3, col);
    draw_line_w((float)(ur - 4), (float)bot, (float)ur, (float)u_turn, 3, col);
}

#define VU_TEX_W 214
#define VU_TEX_H 158

static uint16_t s_vu_dial_rgb565[VU_TEX_W * VU_TEX_H];
static Texture2D s_vu_dial_tex = {0};
static int s_vu_baked_lamp = -1;

static uint16_t pack_rgb565_dither(float rf, float gf, float bf, int x, int y)
{
    static const uint8_t bayer4[4][4] = {
        { 0,  8,  2, 10},
        {12,  4, 14,  6},
        { 3, 11,  1,  9},
        {15,  7, 13,  5},
    };
    float d = ((float)bayer4[y & 3][x & 3] / 16.0f) - 0.5f;
    int r = (int)(rf + d * 8.0f);
    int g = (int)(gf + d * 4.0f);
    int b = (int)(bf + d * 8.0f);
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

/* Pre-bake continuous smooth incandescent tungsten backlight + acrylic sheen into RGB565 once per lamp */
static void ensure_vu_dial_texture(viz_vu_lamp_t lamp_idx)
{
    if (s_vu_baked_lamp == (int)lamp_idx && s_vu_dial_tex.id != 0U) {
        return;
    }
    const vu_lamp_style_t *st = &s_vu_lamps[lamp_idx];

    for (int y = 0; y < VU_TEX_H; ++y) {
        float v = (float)y / (float)(VU_TEX_H - 1);
        /* Base vertical dial tone (darker top -> warm middle -> sunlit bottom) */
        float br = (float)st->dial_top.r * (1.0f - v) + (float)st->dial_bot.r * v;
        float bg = (float)st->dial_top.g * (1.0f - v) + (float)st->dial_bot.g * v;
        float bb = (float)st->dial_top.b * (1.0f - v) + (float)st->dial_bot.b * v;

        /* Smooth top overhang bezel shadow */
        float top_sh = 1.0f - 0.34f * expf(-(float)y * 0.24f);

        for (int x = 0; x < VU_TEX_W; ++x) {
            float u = (float)x / (float)(VU_TEX_W - 1);
            float du = (u - 0.5f) * 2.0f; /* -1..+1 */

            /* Side edge vignette + recessed interior housing shadow */
            float edge_d = (x < VU_TEX_W - 1 - x) ? (float)x : (float)(VU_TEX_W - 1 - x);
            float side_sh = 1.0f - 0.28f * expf(-edge_d * 0.30f);
            float vig = (1.0f - 0.20f * du * du - 0.10f * (1.0f - v) * (1.0f - v)) * top_sh * side_sh;

            float r = br * vig;
            float g = bg * vig;
            float b = bb * vig;

            /* Continuous Gaussian tungsten lamp bloom centered at bottom bezel (0.5, 1.04) */
            float ldx = (u - 0.50f) * 1.35f;
            float ldy = (v - 1.04f);
            float d2 = ldx * ldx + ldy * ldy;

            float g_wide = expf(-d2 * 3.1f) * 0.52f;
            float g_mid  = expf(-d2 * 12.5f) * 0.62f;
            float g_core = expf(-(ldx * ldx * 42.0f + ldy * ldy * 64.0f)) * 0.85f;

            /* Screen-like soft light blend toward tungsten glow colors */
            r = r + ((float)st->lamp_outer.r - r) * g_wide;
            g = g + ((float)st->lamp_outer.g - g) * g_wide;
            b = b + ((float)st->lamp_outer.b - b) * g_wide;

            r = r + ((float)st->lamp_mid.r - r) * g_mid;
            g = g + ((float)st->lamp_mid.g - g) * g_mid;
            b = b + ((float)st->lamp_mid.b - b) * g_mid;

            r = r + ((float)st->lamp_core.r - r) * g_core;
            g = g + ((float)st->lamp_core.g - g) * g_core;
            b = b + ((float)st->lamp_core.b - b) * g_core;

            /* Subtle organic upper-left curved glass reflection (smooth Gaussian, no circle edges) */
            float gx = (u - 0.26f) * 2.9f;
            float gy = (v - 0.22f) * 4.2f;
            float glare = 0.13f * expf(-(gx * gx + gy * gy));
            r = r + (255.0f - r) * glare;
            g = g + (250.0f - g) * glare;
            b = b + (238.0f - b) * glare;

            s_vu_dial_rgb565[y * VU_TEX_W + x] = pack_rgb565_dither(r, g, b, x, y);
        }
    }

    if (s_vu_dial_tex.id == 0U) {
        s_vu_dial_tex = raylib_lite_2d_register_rgb565(s_vu_dial_rgb565, VU_TEX_W, VU_TEX_H);
    }
    s_vu_baked_lamp = (int)lamp_idx;
}

static void render_analog_vu(const app_game_snapshot_t *snap, int width, int height, int slide_x)
{
    viz_vu_lamp_t lamp_idx = (snap->vu_lamp < VIZ_VU_LAMP_COUNT) ? snap->vu_lamp : VIZ_VU_LAMP_AMBER;
    const vu_lamp_style_t *st = &s_vu_lamps[lamp_idx];
    const Color chassis_col = {10, 10, 12, 255};
    const float deg2rad = 3.14159265f / 180.0f;

    /* Matte satin-black Hi-Fi stereo chassis */
    ClearBackground(chassis_col);

    const int win_w = 428;
    const int win_h = 316;
    const int win_x = (width - win_w) / 2 + slide_x;
    const int win_y = (height - win_h) / 2;
    const int cx = win_x + win_w / 2;

    /* 1) Photorealistic baked incandescent backlit glass dial (0 banding, <2 ms blit!) */
    ensure_vu_dial_texture(lamp_idx);
    Rectangle src = {0.0f, 0.0f, (float)VU_TEX_W, (float)VU_TEX_H};
    Rectangle dst = {(float)win_x, (float)win_y, (float)win_w, (float)win_h};
    DrawTexturePro(s_vu_dial_tex, src, dst, (Vector2){0.0f, 0.0f}, 0.0f, WHITE);

    /* Subtle dynamic lamp breathing pulse when music hits peaks */
    if (snap->vu_peak > 0.25f) {
        float pulse_a = (snap->vu_peak - 0.25f) * 0.14f;
        if (pulse_a > 0.12f) pulse_a = 0.12f;
        DrawCircle(cx, win_y + win_h - 4, 88.0f, Fade(st->lamp_core, pulse_a));
    }

    /* 3) Authentic Logarithmic VU Scale Arc & Markings */
    const float pivot_x = (float)cx;
    const float pivot_y = (float)(win_y + win_h + 102);
    const float r_arc = 290.0f;

    /* Left thick '-' anchor bar (-39.5..-35.5 deg) + crisp main dark arc (-35.5..+11.5 deg) */
    draw_vu_arc_band(pivot_x, pivot_y, r_arc - 2.5f, r_arc + 3.0f, -39.5f, -35.5f, 3, st->ink_dark);
    draw_vu_arc_band(pivot_x, pivot_y, r_arc - 1.2f, r_arc + 1.4f, -35.5f,  11.5f, 20, st->ink_dark);

    /* Bold crimson-red overdrive band (+11.5..+36.0 deg) + red end stub (+37.2..+40.0 deg) */
    draw_vu_arc_band(pivot_x, pivot_y, r_arc - 1.5f, r_arc + 5.2f,  11.5f,  36.0f, 12, st->ink_red);
    draw_vu_arc_band(pivot_x, pivot_y, r_arc - 1.5f, r_arc + 5.2f,  37.2f,  40.0f,  2, st->ink_red);

    typedef struct {
        float deg;
        const char *label;
        bool tall;
        bool is_red;
    } vu_tick_t;

    static const vu_tick_t ticks[] = {
        {-34.5f, "20", true,  false},
        {-31.5f, NULL, false, false},
        {-24.0f, "10", true,  false},
        {-18.0f,  "7", true,  false},
        {-14.0f, NULL, false, false},
        {-10.5f,  "5", true,  false},
        { -5.5f, NULL, false, false},
        { -0.5f,  "3", true,  false},
        {  4.5f, NULL, false, false},
        {  8.0f,  "1", true,  false},
        { 11.5f,  "0", true,  true},
        { 17.5f,  "1", true,  true},
        { 23.5f,  "2", true,  true},
        { 29.5f,  "3", true,  true},
        { 35.0f,  "4", true,  true},
    };

    for (size_t i = 0; i < sizeof(ticks) / sizeof(ticks[0]); ++i) {
        float rad = ticks[i].deg * deg2rad;
        float s = sinf(rad);
        float c = cosf(rad);
        float r0 = r_arc + (ticks[i].is_red ? 4.0f : 1.0f);
        float r1 = r_arc + (ticks[i].tall ? 19.0f : 12.0f);
        Color tc = ticks[i].is_red ? st->ink_red : st->ink_dark;
        draw_line_w(pivot_x + r0 * s, pivot_y - r0 * c,
                    pivot_x + r1 * s, pivot_y - r1 * c,
                    ticks[i].tall ? 2 : 1, tc);

        if (ticks[i].label) {
            float rl = r_arc + 33.0f;
            int lx = (int)lroundf(pivot_x + rl * s);
            int ly = (int)lroundf(pivot_y - rl * c);
            int tw = MeasureText(ticks[i].label, 16);
            DrawText(ticks[i].label, lx - tw / 2, ly - 8, 16, tc);
        }
    }

    /* '-' and '+' polarity emblems at both ends of the arc */
    {
        float rad_m = -42.5f * deg2rad;
        int mx = (int)lroundf(pivot_x + (r_arc - 2.0f) * sinf(rad_m));
        int my = (int)lroundf(pivot_y - (r_arc - 2.0f) * cosf(rad_m));
        DrawRectangle(mx - 6, my, 12, 3, st->ink_dark);

        float rad_p = 42.5f * deg2rad;
        int ppx = (int)lroundf(pivot_x + (r_arc - 2.0f) * sinf(rad_p));
        int ppy = (int)lroundf(pivot_y - (r_arc - 2.0f) * cosf(rad_p));
        DrawRectangle(ppx - 6, ppy, 12, 3, st->ink_red);
        DrawRectangle(ppx - 1, ppy - 5, 3, 13, st->ink_red);
    }

    /* Sub-scale percentage markings below arc: 0, 50, 100 (matching photo) */
    {
        typedef struct { float deg; const char *txt; bool dot; } sub_mark_t;
        static const sub_mark_t subs[] = {
            {-33.5f,   "0", false},
            {-12.0f,  "50", true},
            { 11.5f, "100", true},
        };
        for (size_t i = 0; i < 3; ++i) {
            float rad = subs[i].deg * deg2rad;
            float s = sinf(rad), c = cosf(rad);
            if (subs[i].dot) {
                int dx = (int)lroundf(pivot_x + (r_arc - 9.0f) * s);
                int dy = (int)lroundf(pivot_y - (r_arc - 9.0f) * c);
                DrawCircle(dx, dy, 2.0f, st->ink_dark);
            }
            int tx = (int)lroundf(pivot_x + (r_arc - 22.0f) * s);
            int ty = (int)lroundf(pivot_y - (r_arc - 22.0f) * c);
            int tw = MeasureText(subs[i].txt, 12);
            DrawText(subs[i].txt, tx - tw / 2, ty - 6, 12, st->ink_dark);
        }
    }

    /* 4) Centered vintage silkscreened "V U" emblem */
    draw_vu_emblem(cx, win_y + 206, st->ink_vu);

    /* 5) Moving-coil VU needle + realistic soft cast shadow */
    float needle_norm = snap->vu_needle;
    if (needle_norm < 0.0f) needle_norm = 0.0f;
    if (needle_norm > 1.04f) needle_norm = 1.04f;
    float needle_deg = -35.0f + needle_norm * 70.5f;
    float nrad = needle_deg * deg2rad;
    float ns = sinf(nrad);
    float nc = cosf(nrad);

    /* Start needle right at the bottom diffuser housing (clipped inside glass window!) */
    float r_bot_clip = (pivot_y - (float)(win_y + win_h - 4)) / nc;
    float r_tip = r_arc + 22.0f;

    float nx0 = pivot_x + r_bot_clip * ns;
    float ny0 = pivot_y - r_bot_clip * nc;
    float nx1 = pivot_x + r_tip * ns;
    float ny1 = pivot_y - r_tip * nc;

    /* Soft dark cast drop shadow on dial behind needle (works cleanly on amber, ivory & blue) */
    draw_line_w(nx0 + 4.0f, ny0 + 3.0f, nx1 + 4.0f, ny1 + 3.0f, 2, Fade((Color){10, 10, 14, 255}, 0.22f));
    /* Crisp tapered needle pointer */
    draw_line_w(nx0, ny0, nx1, ny1, 2, st->needle);
    DrawLine((int)lroundf(nx0), (int)lroundf(ny0), (int)lroundf(nx1), (int)lroundf(ny1), st->needle);

    /* 6) Frosted bottom incandescent lamp diffuser lens & bright filament glare */
    Rectangle lens = {(float)(cx - 56), (float)(win_y + win_h - 14), 112.0f, 14.0f};
    DrawRectangleRounded(lens, 0.55f, 4, Fade(st->lamp_mid, 0.52f));
    DrawRectangle(cx - 26, win_y + win_h - 7, 52, 5, Fade(st->lamp_core, 0.85f));
    DrawRectangle(cx - 12, win_y + win_h - 6, 24, 3, Fade((Color){255, 255, 255, 255}, 0.80f));

    /* 7) Outer matte-black Hi-Fi faceplate mask (cleanly clips all glow & needle margins!) */
    if (win_y > 0) {
        DrawRectangle(0, 0, width, win_y, chassis_col);
    }
    if (win_y + win_h < height) {
        DrawRectangle(0, win_y + win_h, width, height - (win_y + win_h), chassis_col);
    }
    if (win_x > 0) {
        DrawRectangle(0, win_y, win_x, win_h, chassis_col);
    }
    if (win_x + win_w < width) {
        DrawRectangle(win_x + win_w, win_y, width - (win_x + win_w), win_h, chassis_col);
    }

    /* 8) 3D Chamfered Acrylic / Metallic Recessed Bezel Frame (exact reference framing!) */
    DrawRectangleLines(win_x - 3, win_y - 3, win_w + 6, win_h + 6, st->bezel_lo);
    DrawRectangleLines(win_x - 2, win_y - 2, win_w + 4, win_h + 4, st->bezel_hi);
    DrawRectangleLines(win_x - 1, win_y - 1, win_w + 2, win_h + 2, Fade(st->lamp_mid, 0.65f));
    DrawRectangleLines(win_x,     win_y,     win_w,     win_h,     Fade(st->bezel_lo, 0.75f));
}

/* ==================== CIRCULAR HALFTONE RADIAL DOT VISUALIZER ==================== */

#define RADIAL_SPOKES 40
#define RADIAL_RINGS  12
#define RADIAL_STOPS  7

static const Color s_radial_palettes[VIZ_RADIAL_COUNT][RADIAL_STOPS] = {
    [VIZ_RADIAL_SPECTRUM] = {
        /* Exact match to uploaded circular halftone reference: tight red-orange core -> lush vivid green -> electric blue tips */
        {236,  54,  18, 255}, /* 0: Tight Inner Red-Orange */
        {178, 152,  20, 255}, /* 1: Warm Olive-Amber transition */
        { 32, 234,  44, 255}, /* 2: Vivid Neon Green */
        { 14, 224,  72, 255}, /* 3: Lush Emerald Green */
        {  6, 188, 168, 255}, /* 4: Teal Cyan */
        { 14, 118, 246, 255}, /* 5: Bright Electric Blue */
        { 28,  46, 255, 255}, /* 6: Deep Cobalt Blue tips */
    },
    [VIZ_RADIAL_CYBER] = {
        {255, 230, 118, 255},
        {255,  72, 158, 255},
        {222,  44, 240, 255},
        {134,  52, 255, 255},
        { 52, 120, 255, 255},
        { 18, 212, 255, 255},
        {116, 255, 242, 255},
    },
    [VIZ_RADIAL_SOLAR] = {
        {255, 246, 198, 255},
        {255, 224,  56, 255},
        {255, 166,  24, 255},
        {255,  98,  20, 255},
        {240,  38,  38, 255},
        {182,  18,  56, 255},
        {112,  16,  64, 255},
    },
    [VIZ_RADIAL_AURORA] = {
        {232, 255, 252, 255},
        { 98, 255, 218, 255},
        { 28, 232, 164, 255},
        { 14, 198, 218, 255},
        { 28, 134, 255, 255},
        { 40,  72, 242, 255},
        { 84,  38, 206, 255},
    },
};

static Color sample_radial_gradient(const Color stops[RADIAL_STOPS], float t)
{
    if (t <= 0.0f) return stops[0];
    if (t >= 1.0f) return stops[RADIAL_STOPS - 1];
    float scaled = t * (float)(RADIAL_STOPS - 1);
    int idx = (int)scaled;
    if (idx >= RADIAL_STOPS - 1) return stops[RADIAL_STOPS - 1];
    float frac = scaled - (float)idx;
    const Color *a = &stops[idx];
    const Color *b = &stops[idx + 1];
    return (Color){
        clamp_u8((int)((float)a->r + ((float)b->r - (float)a->r) * frac)),
        clamp_u8((int)((float)a->g + ((float)b->g - (float)a->g) * frac)),
        clamp_u8((int)((float)a->b + ((float)b->b - (float)a->b) * frac)),
        255,
    };
}

static void render_radial_dot(const app_game_snapshot_t *snap, int width, int height, int slide_x)
{
    static const Color bg_col = {11, 12, 14, 255};
    /* Organic cyclic permutation of the 12 FFT bands so bass/mid/treble form varied starburst lobes */
    static const uint8_t band_ring_map[VIZ_BAND_COUNT] = {
        0, 5, 9, 2, 7, 11, 1, 6, 10, 3, 8, 4
    };

    ClearBackground(bg_col);

    viz_radial_palette_t pal_idx =
        (snap->radial_palette < VIZ_RADIAL_COUNT) ? snap->radial_palette : VIZ_RADIAL_SPECTRUM;
    const Color *stops = s_radial_palettes[pal_idx];

    /* Gentle IMU parallax + horizontal swipe offset */
    int par_x = (int)(snap->tilt_x * 9.0f);
    int par_y = (int)(snap->tilt_y * 9.0f);
    float cx = (float)(width / 2 + par_x + slide_x);
    float cy = (float)(height / 2 + par_y);

    /* Precompute ring radii (spaced cleanly for bold 1.5x larger glowing dots without clumping) */
    float ring_r[RADIAL_RINGS];
    Color ring_col[RADIAL_RINGS];
    for (int k = 0; k < RADIAL_RINGS; ++k) {
        float fk = (float)k;
        float t = fk / (float)(RADIAL_RINGS - 1);
        ring_r[k] = 56.0f + fk * 12.2f + fk * fk * 0.28f;
        ring_col[k] = sample_radial_gradient(stops, t);
    }

    /* Slow organic rotation so the radial burst feels alive */
    float rot = (float)snap->tick * 0.0055f;
    const float two_pi = 6.28318530f;

    /* Pre-sample smooth interpolated spoke amplitudes (54-60 spokes across 12 cyclic bands) */
    float spoke_amp[RADIAL_SPOKES];
    for (int s = 0; s < RADIAL_SPOKES; ++s) {
        float pos = ((float)s / (float)RADIAL_SPOKES) * (float)VIZ_BAND_COUNT;
        int i0 = (int)floorf(pos) % VIZ_BAND_COUNT;
        int i1 = (i0 + 1) % VIZ_BAND_COUNT;
        float frac = pos - floorf(pos);
        /* Smooth cosine interpolation between adjacent bands */
        float mu = 0.5f * (1.0f - cosf(frac * 3.14159265f));
        float b0 = snap->bands[band_ring_map[i0]];
        float b1 = snap->bands[band_ring_map[i1]];
        float p0 = snap->peaks[band_ring_map[i0]];
        float p1 = snap->peaks[band_ring_map[i1]];
        float amp = (b0 + (b1 - b0) * mu) * 0.78f + (p0 + (p1 - p0) * mu) * 0.22f;

        /* Subtle lobe modulation for crisp starburst silhouettes (like reference image) */
        float ang = ((float)s / (float)RADIAL_SPOKES) * two_pi;
        float lobe = 0.86f + 0.14f * cosf(ang * 6.0f + 0.4f);
        amp *= lobe;
        if (amp > 1.0f) amp = 1.0f;
        spoke_amp[s] = amp;
    }

    /* Draw concentric halftone dots along every radial spoke (no center text!) */
    for (int s = 0; s < RADIAL_SPOKES; ++s) {
        float ang = rot + ((float)s / (float)RADIAL_SPOKES) * two_pi;
        float ca = cosf(ang);
        float sa = sinf(ang);

        /* Always keep ~2.5 subtle inner core rings alive; bold audio bursts shoot out to full blue star tips */
        float boosted = powf(spoke_amp[s], 0.76f);
        float active = 2.4f + boosted * (float)(RADIAL_RINGS - 2.4f);
        if (active > (float)RADIAL_RINGS) active = (float)RADIAL_RINGS;
        int max_k = (int)floorf(active);
        if (max_k >= RADIAL_RINGS) max_k = RADIAL_RINGS - 1;

        for (int k = 0; k <= max_k; ++k) {
            float rad = ring_r[k];
            int dx = (int)lroundf(cx + rad * ca);
            int dy = (int)lroundf(cy + rad * sa);

            /* Bold 1.5x larger halftone dot-size envelope:
             * Crisp inner core (k=0..1) -> big lush glowing mid orbs (r~7.3px) -> tapered outer tips */
            float inner_ramp = (k < 3) ? (0.34f + 0.66f * ((float)k / 3.0f)) : 1.0f;
            float tip_dist = active - (float)k; /* distance remaining to outer tip of this spoke */
            float outer_taper = (tip_dist < 3.4f) ? (0.28f + 0.72f * (tip_dist / 3.4f)) : 1.0f;
            if (outer_taper < 0.27f) outer_taper = 0.27f;

            float dot_r = 7.3f * inner_ramp * outer_taper;
            if (dot_r < 2.0f) dot_r = 2.0f;

            /* Subtle tip fade for delicate outer blue sparkle */
            Color dc = ring_col[k];
            if (tip_dist < 1.2f) {
                float fade_k = 0.55f + 0.45f * (tip_dist / 1.2f);
                dc = scale_color(dc, fade_k, 0);
            }
            DrawCircle(dx, dy, dot_r, dc);
        }
    }
}

static void draw_iso_diamond(int cx, int cy, int hw, int hh, Color col)
{
    Vector2 t = {(float)cx, (float)(cy - hh)};
    Vector2 l = {(float)(cx - hw), (float)cy};
    Vector2 r = {(float)(cx + hw), (float)cy};
    Vector2 b = {(float)cx, (float)(cy + hh)};
    DrawTriangle(t, l, b, col);
    DrawTriangle(t, b, r, col);
}

/* Isometric floor grid strictly anchored to the foreground floor plane (v >= 0),
 * leaving pure deep midnight-navy sky above and behind the equalizer columns. */
static void draw_isometric_floor_grid(int width, int height, int ox, int oy,
                                      float bass_pulse, Color accent)
{
    (void)width;
    (void)height;

    const int gx0 = ox - ISO_HW;
    const int gy0 = oy + ISO_HH - 4;
    const int ux = ISO_COL_DX;
    const int uy = ISO_COL_DY;
    const int vx = -ISO_COL_DX;
    const int vy = ISO_COL_DY + 3;

    const int u_min = -4;
    const int u_max = VIZ_BAND_COUNT + 3;
    const int v_max = 12;

    float pulse = 0.22f + 0.22f * bass_pulse;

    /* Family A: lines parallel to the diagonal bar axis (u_min..u_max) for each depth v >= 0 */
    for (int v = 0; v <= v_max; ++v) {
        float fade = 1.0f - (float)v / (float)(v_max + 2);
        if (fade < 0.14f) fade = 0.14f;
        float k = pulse * fade;
        Color line_col = {
            clamp_u8(12 + (int)((16.0f + (float)accent.r * 0.24f) * k)),
            clamp_u8(20 + (int)((32.0f + (float)accent.g * 0.28f) * k)),
            clamp_u8(42 + (int)((64.0f + (float)accent.b * 0.42f) * k)),
            255
        };
        int x0 = gx0 + u_min * ux + v * vx;
        int y0 = gy0 + u_min * uy + v * vy;
        int x1 = gx0 + u_max * ux + v * vx;
        int y1 = gy0 + u_max * uy + v * vy;
        DrawLine(x0, y0, x1, y1, line_col);
    }

    /* Family B: crossing foreground depth lines starting right at v = 0 (base of columns) */
    Color cross_col = {
        clamp_u8(14 + (int)((18.0f + (float)accent.r * 0.20f) * pulse)),
        clamp_u8(22 + (int)((34.0f + (float)accent.g * 0.24f) * pulse)),
        clamp_u8(46 + (int)((68.0f + (float)accent.b * 0.36f) * pulse)),
        255
    };
    for (int u = u_min; u <= u_max; ++u) {
        int x0 = gx0 + u * ux;
        int y0 = gy0 + u * uy;
        int x1 = x0 + v_max * vx;
        int y1 = y0 + v_max * vy;
        DrawLine(x0, y0, x1, y1, cross_col);
    }
}

/* Draw one 3D isometric pixel/dot cube whose TOP diamond is centered at (cx, top_y).
 * Matches the uploaded reference art:
 * - Bright top diamond + subtle inner highlight
 * - Saturated left face + bottom dot shadow strip
 * - Deeper right face + Bayer/halftone pixel dot dithering gradient
 * - Crisp dark comic/pixel outline on all 6 outer + 3 inner edges */
static void draw_iso_dot_cube(int cx, int top_y, Color base, bool is_top_cap, bool is_floating)
{
    Color top_col   = scale_color(base, 1.14f, 24);
    Color left_col  = base;
    Color right_col = scale_color(base, 0.74f, 0);
    Color dot_dark  = scale_color(base, 0.30f, 0);
    Color rim_hi    = scale_color(base, 1.25f, 56);

    /* Subtle atmospheric glow behind floating peak cubes (lightweight for 30 FPS) */
    if (is_floating) {
        DrawCircle(cx, top_y + 2, (float)(ISO_HW + 8), Fade(base, 0.065f));
    } else if (is_top_cap) {
        DrawCircle(cx, top_y + 2, (float)(ISO_HW + 6), Fade(base, 0.045f));
    }

    /* 7 key vertices of the isometric cube */
    Vector2 v_top = {(float)cx, (float)(top_y - ISO_HH)};
    Vector2 v_l   = {(float)(cx - ISO_HW), (float)top_y};
    Vector2 v_r   = {(float)(cx + ISO_HW), (float)top_y};
    Vector2 v_mid = {(float)cx, (float)(top_y + ISO_HH)};
    Vector2 v_bl  = {(float)(cx - ISO_HW), (float)(top_y + ISO_SH)};
    Vector2 v_br  = {(float)(cx + ISO_HW), (float)(top_y + ISO_SH)};
    Vector2 v_bot = {(float)cx, (float)(top_y + ISO_HH + ISO_SH)};

    /* 1) Top diamond face (strictly CCW in screen space) */
    DrawTriangle(v_top, v_l, v_mid, top_col);
    DrawTriangle(v_top, v_mid, v_r, top_col);

    /* 2) Left front face */
    DrawTriangle(v_l, v_bl, v_bot, left_col);
    DrawTriangle(v_l, v_bot, v_mid, left_col);

    /* 3) Right side face */
    DrawTriangle(v_mid, v_bot, v_br, right_col);
    DrawTriangle(v_mid, v_br, v_r, right_col);

    /* 4) Comic / Pixel Halftone Dot Dithering on Right Face (signature look of reference!) */
    /* Ordered halftone 2x2 dot matrix on a clean 3px pitch; denser near right & bottom */
    for (int dx = 2; dx < ISO_HW - 1; dx += 3) {
        int y_start = top_y + ISO_HH - (dx * ISO_HH) / ISO_HW;
        int y_end = y_start + ISO_SH;
        for (int py = y_start + 2; py < y_end - 1; py += 3) {
            int local_y = py - y_start;
            int weight = (dx * 5) / ISO_HW + (local_y * 4) / ISO_SH;
            int phase = ((dx / 3) + (py / 3)) & 3;
            bool draw_dot = false;
            if (weight >= 5) {
                draw_dot = (phase != 0);
            } else if (weight >= 3) {
                draw_dot = ((phase & 1) == 0);
            } else if (weight >= 2) {
                draw_dot = (phase == 0);
            }
            if (draw_dot) {
                DrawRectangle(cx + dx, py, 2, 2, dot_dark);
            }
        }
    }

    /* Subtle bottom-edge dot stipple on Left Face (matches fine shading on reference) */
    for (int dx = 3; dx < ISO_HW - 1; dx += 4) {
        int y_bot_edge = top_y + ISO_SH + (dx * ISO_HH) / ISO_HW;
        DrawRectangle(cx - ISO_HW + dx, y_bot_edge - 3, 2, 2, dot_dark);
    }

    /* Crisp pixel sheen along top-left diamond rim */
    DrawLine(cx - ISO_HW + 3, top_y - 1, cx - 1, top_y - ISO_HH + 2, Fade(rim_hi, 0.65f));

    /* 5) Bold crisp dark arcade/comic outlines on all 9 visible edges */
    draw_thick_line((int)v_top.x, (int)v_top.y, (int)v_l.x, (int)v_l.y, COL_OUTLINE);
    draw_thick_line((int)v_top.x, (int)v_top.y, (int)v_r.x, (int)v_r.y, COL_OUTLINE);
    draw_thick_line((int)v_l.x, (int)v_l.y, (int)v_mid.x, (int)v_mid.y, COL_OUTLINE);
    draw_thick_line((int)v_r.x, (int)v_r.y, (int)v_mid.x, (int)v_mid.y, COL_OUTLINE);
    draw_thick_line((int)v_l.x, (int)v_l.y, (int)v_bl.x, (int)v_bl.y, COL_OUTLINE);
    draw_thick_line((int)v_r.x, (int)v_r.y, (int)v_br.x, (int)v_br.y, COL_OUTLINE);
    draw_thick_line((int)v_mid.x, (int)v_mid.y, (int)v_bot.x, (int)v_bot.y, COL_OUTLINE);
    draw_thick_line((int)v_bl.x, (int)v_bl.y, (int)v_bot.x, (int)v_bot.y, COL_OUTLINE);
    draw_thick_line((int)v_br.x, (int)v_br.y, (int)v_bot.x, (int)v_bot.y, COL_OUTLINE);
    /* Reinforce vertical edges at +1px X for crisp 2px uniform line weight */
    DrawLine((int)v_l.x + 1, (int)v_l.y, (int)v_bl.x + 1, (int)v_bl.y, COL_OUTLINE);
    DrawLine((int)v_r.x - 1, (int)v_r.y, (int)v_br.x - 1, (int)v_br.y, COL_OUTLINE);
    DrawLine((int)v_mid.x + 1, (int)v_mid.y, (int)v_bot.x + 1, (int)v_bot.y, COL_OUTLINE);
}

static void draw_page_dots(const app_game_snapshot_t *snap, int width, int height, Color accent, float alpha)
{
    int cy = height - 26;
    int cx = width / 2;
    int spacing = 16;
    int start_x = cx - ((VIZ_MODE_COUNT - 1) * spacing) / 2;
    for (int m = 0; m < VIZ_MODE_COUNT; ++m) {
        int dx = start_x + m * spacing;
        bool active = ((int)snap->mode == m);
        Color col = active ? Fade(accent, 0.92f * alpha) : Fade(COL_HUD_TEXT, 0.30f * alpha);
        DrawCircle(dx, cy, active ? 4.0f : 3.0f, col);
    }
}

static void draw_transient_hud(const app_game_snapshot_t *snap, int width, int height, Color accent)
{
    /* Show page dots subtly while dragging horizontally even before HUD appears */
    if (snap->hud_kind == VIZ_HUD_NONE || snap->hud_ticks == 0U) {
        if (fabsf(snap->slide_offset) > 4.0f) {
            draw_page_dots(snap, width, height, accent, 0.85f);
        }
        return;
    }
    float alpha = 1.0f;
    if (snap->hud_ticks < 14U) {
        alpha = (float)snap->hud_ticks / 14.0f;
    }

    int pill_w = 228;
    int pill_h = 34;
    int px = (width - pill_w) / 2;
    int py = 18; /* R60 corner-safe top center */

    Rectangle box = {(float)px, (float)py, (float)pill_w, (float)pill_h};
    DrawRectangleRounded(box, 0.48f, 6, Fade(COL_HUD_BG, 0.88f * alpha));
    DrawRectangleRoundedLines(box, 0.48f, 6, Fade(accent, 0.90f * alpha));

    if (snap->hud_kind == VIZ_HUD_THEME) {
        char buf[32];
        snprintf(buf, sizeof(buf), "THEME: %s", viz_theme_name(snap->theme));
        int tw = MeasureText(buf, 15);
        DrawRectangle(px + 14, py + 11, 10, 10, Fade(accent, alpha));
        DrawText(buf, (width - tw) / 2 + 6, py + 10, 15, Fade(COL_HUD_TEXT, alpha));
    } else if (snap->hud_kind == VIZ_HUD_VU_LAMP) {
        char buf[32];
        snprintf(buf, sizeof(buf), "LAMP: %s", viz_vu_lamp_name(snap->vu_lamp));
        int tw = MeasureText(buf, 15);
        DrawCircle(px + 20, py + 17, 5.0f, Fade(accent, alpha));
        DrawText(buf, (width - tw) / 2 + 6, py + 10, 15, Fade(COL_HUD_TEXT, alpha));
    } else if (snap->hud_kind == VIZ_HUD_RADIAL_PAL) {
        char buf[32];
        snprintf(buf, sizeof(buf), "COLOR: %s", viz_radial_palette_name(snap->radial_palette));
        int tw = MeasureText(buf, 15);
        DrawCircle(px + 20, py + 17, 5.0f, Fade(accent, alpha));
        DrawText(buf, (width - tw) / 2 + 6, py + 10, 15, Fade(COL_HUD_TEXT, alpha));
    } else if (snap->hud_kind == VIZ_HUD_MODE) {
        char buf[32];
        snprintf(buf, sizeof(buf), "VIEW: %s", viz_mode_name(snap->mode));
        int tw = MeasureText(buf, 15);
        DrawText(buf, (width - tw) / 2, py + 10, 15, Fade(COL_HUD_TEXT, alpha));
    } else if (snap->hud_kind == VIZ_HUD_GAIN) {
        char buf[24];
        snprintf(buf, sizeof(buf), "GAIN %.1fX", (double)snap->gain);
        DrawText(buf, px + 14, py + 10, 14, Fade(COL_HUD_TEXT, alpha));
        /* Segmented pixel gain bar */
        int bar_x = px + 110;
        int bar_y = py + 11;
        int filled = (int)lroundf(((snap->gain - 0.50f) / 2.50f) * 8.0f);
        if (filled < 1) filled = 1;
        if (filled > 8) filled = 8;
        for (int s = 0; s < 8; ++s) {
            Color sc = (s < filled) ? Fade(accent, alpha) : Fade(COL_OUTLINE, 0.8f * alpha);
            DrawRectangle(bar_x + s * 12, bar_y, 9, 12, sc);
        }
    } else if (snap->hud_kind == VIZ_HUD_SOURCE) {
        bool is_mic = (snap->source == VIZ_SOURCE_MIC);
        Color dot = is_mic ? (Color){56, 232, 148, 255} : (Color){66, 198, 255, 255};
        const char *label = is_mic ? "MODE: LIVE MIC" : "MODE: DEMO BEAT";
        int tw = MeasureText(label, 15);
        DrawCircle(px + 20, py + 17, 5.0f, Fade(dot, alpha));
        DrawText(label, (width - tw) / 2 + 6, py + 10, 15, Fade(COL_HUD_TEXT, alpha));
    }

    draw_page_dots(snap, width, height, accent, alpha);
}

void viz_view_render(const app_game_snapshot_t *snap, int width, int height)
{
    if (!snap) {
        return;
    }

    int slide_x = (int)lroundf(snap->slide_offset);
    Color accent;

    if (snap->mode == VIZ_MODE_ANALOG_VU) {
        viz_vu_lamp_t lamp_idx = (snap->vu_lamp < VIZ_VU_LAMP_COUNT) ? snap->vu_lamp : VIZ_VU_LAMP_AMBER;
        accent = s_vu_lamps[lamp_idx].accent;
        render_analog_vu(snap, width, height, slide_x);
    } else if (snap->mode == VIZ_MODE_RADIAL_DOT) {
        viz_radial_palette_t pal_idx =
            (snap->radial_palette < VIZ_RADIAL_COUNT) ? snap->radial_palette : VIZ_RADIAL_SPECTRUM;
        accent = s_radial_palettes[pal_idx][3];
        render_radial_dot(snap, width, height, slide_x);
    } else {
        viz_theme_t theme = (snap->theme < VIZ_THEME_COUNT) ? snap->theme : VIZ_THEME_VU_METER;
        bool is_vu_meter = (theme == VIZ_THEME_VU_METER);
        const Color *pal = s_palettes[theme];
        accent = is_vu_meter ? s_vu_height_colors[3] : pal[6];

        /* 1) Deep midnight-navy OLED backdrop (fast solid clear for locked 30 FPS) */
        ClearBackground(COL_BG_TOP);

        /* Subtle IMU parallax + horizontal swipe offset */
        int par_x = (int)(snap->tilt_x * 9.0f);
        int par_y = (int)(snap->tilt_y * 7.0f);
        int ox = ISO_ORIGIN_X + par_x + slide_x;
        int oy = ISO_ORIGIN_Y + par_y;

        /* 2) Isometric neon floor perspective grid (cool accent from left side of palette) */
        draw_isometric_floor_grid(width, height, ox, oy, snap->bass_pulse, pal[1]);

        /* 3) Crisp isometric diamond floor reflection under every column */
        for (int i = 0; i < VIZ_BAND_COUNT; ++i) {
            int cx = ox + i * ISO_COL_DX;
            int base_y = oy + i * ISO_COL_DY;
            float energy = 0.30f + 0.70f * snap->bands[i];
            Color floor_col = is_vu_meter ? s_vu_height_colors[0] : pal[i];
            draw_iso_diamond(cx - 6, base_y + ISO_HH + 4, ISO_HW + 5, ISO_HH + 3,
                             Fade(floor_col, 0.14f * energy));
        }

        /* 4) Painter's algorithm (back-to-front: col 0 top-left -> col 11 bottom-right) */
        for (int i = 0; i < VIZ_BAND_COUNT; ++i) {
            int cx = ox + i * ISO_COL_DX;
            int base_y = oy + i * ISO_COL_DY;
            Color col = pal[i];

            /* Quantize band level into stacked 3D cubes (always keep 1 base cube alive for style!) */
            float scaled = snap->bands[i] * (float)(VIZ_MAX_CUBES - 1);
            int solid_cubes = 1 + (int)floorf(scaled + 0.20f);
            if (solid_cubes < 1) solid_cubes = 1;
            if (solid_cubes > VIZ_MAX_CUBES) solid_cubes = VIZ_MAX_CUBES;

            for (int c = 0; c < solid_cubes; ++c) {
                Color c_col;
                if (is_vu_meter) {
                    /* Height-based bottom->top gradient: lime -> yellow -> orange -> red */
                    c_col = s_vu_height_colors[c];
                } else {
                    /* Subtle vertical brightness gradient: top blocks glow slightly brighter */
                    float lift = 0.86f + 0.18f * ((float)c / (float)(VIZ_MAX_CUBES - 1));
                    c_col = scale_color(col, lift, 0);
                }
                int cube_top_y = base_y - ISO_SH - c * ISO_STACK_STEP;
                draw_iso_dot_cube(cx, cube_top_y, c_col, (c == solid_cubes - 1), false);
            }

            /* Floating peak-hold cube hovering cleanly above the stack (like ref image right!) */
            float peak_level = 1.0f + snap->peaks[i] * (float)(VIZ_MAX_CUBES - 1);
            int peak_idx = (int)floorf(peak_level + 0.20f);
            if (peak_idx >= solid_cubes + 1 && peak_idx <= VIZ_MAX_CUBES) {
                /* Smooth fractional glide while descending */
                float frac_y = (peak_level - 1.0f) * (float)ISO_STACK_STEP;
                int float_top_y = base_y - ISO_SH - (int)lroundf(frac_y);
                int min_clear_y = base_y - ISO_SH - solid_cubes * ISO_STACK_STEP - 4;
                if (float_top_y > min_clear_y) {
                    float_top_y = min_clear_y;
                }
                Color peak_col;
                if (is_vu_meter) {
                    int p_ci = peak_idx - 1;
                    if (p_ci < 0) p_ci = 0;
                    if (p_ci >= VIZ_MAX_CUBES) p_ci = VIZ_MAX_CUBES - 1;
                    peak_col = scale_color(s_vu_height_colors[p_ci], 1.06f, 12);
                } else {
                    peak_col = scale_color(col, 1.08f, 16);
                }
                draw_iso_dot_cube(cx, float_top_y, peak_col, true, true);
            }
        }
    }

    /* 5) Transient minimal HUD (only visible briefly after tap/swipe/long-press) */
    draw_transient_hud(snap, width, height, accent);

    if (snap->paused) {
        DrawRectangle(0, 0, width, height, Fade(COL_BG_TOP, 0.72f));
        Rectangle card = {(float)(width / 2 - 96), (float)(height / 2 - 36), 192.0f, 72.0f};
        DrawRectangleRounded(card, 0.28f, 8, COL_HUD_BG);
        DrawRectangleRoundedLines(card, 0.28f, 8, accent);
        int tw = MeasureText("PAUSED", 26);
        DrawText("PAUSED", (width - tw) / 2, height / 2 - 14, 26, accent);
    }
}
