// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "private/cam_rps_view.h"
#include "private/kr_font.h"
#include "private/rps_view.h"
#include "raylib_lite_raylib.h"

/* Arcade pixel-art palette tuned for ESP-Mosaico 480x480 RGB565 panel. */
static const Color COL_BG_TOP        = {12, 16, 32, 255};
static const Color COL_BG_BOTTOM     = {26, 18, 48, 255};
static const Color COL_PANEL         = {26, 34, 58, 255};
static const Color COL_PANEL_DARK    = {18, 24, 42, 255};
static const Color COL_BORDER        = {62, 78, 120, 255};
static const Color COL_TEXT_MAIN     = {246, 249, 255, 255};
static const Color COL_TEXT_MUTED    = {154, 170, 206, 255};

static const Color COL_CYAN          = {66, 198, 255, 255};
static const Color COL_CYAN_DARK     = {22, 68, 108, 255};
static const Color COL_GOLD          = {255, 210, 74, 255};
static const Color COL_GOLD_DARK     = {118, 86, 20, 255};
static const Color COL_GREEN         = {56, 232, 148, 255};
static const Color COL_GREEN_DARK    = {20, 96, 68, 255};
static const Color COL_RED           = {255, 88, 108, 255};
static const Color COL_RED_DARK      = {116, 28, 44, 255};
static const Color COL_ORANGE        = {255, 164, 54, 255};

/* Palette indices for the 60x60 3D voxel pixel-art hand buffer. */
enum {
    HPX_EMPTY = 0,
    HPX_OUTLINE = 1,
    HPX_SKIN_HI = 2,
    HPX_SKIN_MID = 3,
    HPX_SKIN_SHADE = 4,
    HPX_SKIN_DEEP = 5,
    HPX_CUFF_HI = 6,
    HPX_CUFF_MID = 7,
    HPX_CUFF_DARK = 8,
    HPX_ACCENT = 9,
};

static const Color s_hand_palette[10] = {
    [HPX_EMPTY]      = {0, 0, 0, 0},
    [HPX_OUTLINE]    = {22, 26, 46, 255},
    [HPX_SKIN_HI]    = {255, 236, 214, 255},
    [HPX_SKIN_MID]   = {244, 208, 174, 255},
    [HPX_SKIN_SHADE] = {212, 164, 128, 255},
    [HPX_SKIN_DEEP]  = {166, 116, 86, 255},
    [HPX_CUFF_HI]    = {92, 218, 255, 255},
    [HPX_CUFF_MID]   = {46, 152, 224, 255},
    [HPX_CUFF_DARK]  = {24, 88, 148, 255},
    [HPX_ACCENT]     = {255, 212, 76, 255},
};

typedef struct {
    float x, y, z;
} v3_t;

static v3_t v3_rot_x(v3_t v, float a)
{
    float c = cosf(a), s = sinf(a);
    return (v3_t){v.x, v.y * c - v.z * s, v.y * s + v.z * c};
}

static v3_t v3_rot_y(v3_t v, float a)
{
    float c = cosf(a), s = sinf(a);
    return (v3_t){v.x * c + v.z * s, v.y, -v.x * s + v.z * c};
}

static v3_t v3_rot_z(v3_t v, float a)
{
    float c = cosf(a), s = sinf(a);
    return (v3_t){v.x * c - v.y * s, v.x * s + v.y * c, v.z};
}

static v3_t v3_add(v3_t a, v3_t b)
{
    return (v3_t){a.x + b.x, a.y + b.y, a.z + b.z};
}

static v3_t v3_sub(v3_t a, v3_t b)
{
    return (v3_t){a.x - b.x, a.y - b.y, a.z - b.z};
}

static v3_t v3_cross(v3_t a, v3_t b)
{
    return (v3_t){
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

static float v3_dot(v3_t a, v3_t b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static float edge_fn(float ax, float ay, float bx, float by, float cx, float cy)
{
    return (cx - ax) * (by - ay) - (cy - ay) * (bx - ax);
}

static void raster_tri_z(cam_rps_view_state_t *view,
                         float x0, float y0, float z0,
                         float x1, float y1, float z1,
                         float x2, float y2, float z2,
                         uint8_t color_idx)
{
    float area = edge_fn(x0, y0, x1, y1, x2, y2);
    if (fabsf(area) < 0.25f) {
        return;
    }
    if (area < 0.0f) {
        float tx = x1, ty = y1, tz = z1;
        x1 = x2; y1 = y2; z1 = z2;
        x2 = tx; y2 = ty; z2 = tz;
        area = -area;
    }
    float inv_area = 1.0f / area;

    int min_x = (int)floorf(fminf(x0, fminf(x1, x2)));
    int max_x = (int)ceilf(fmaxf(x0, fmaxf(x1, x2)));
    int min_y = (int)floorf(fminf(y0, fminf(y1, y2)));
    int max_y = (int)ceilf(fmaxf(y0, fmaxf(y1, y2)));

    if (min_x < 1) min_x = 1;
    if (min_y < 1) min_y = 1;
    if (max_x > CAM_RPS_HAND_GRID - 2) max_x = CAM_RPS_HAND_GRID - 2;
    if (max_y > CAM_RPS_HAND_GRID - 2) max_y = CAM_RPS_HAND_GRID - 2;

    for (int py = min_y; py <= max_y; ++py) {
        float fy = (float)py + 0.5f;
        for (int px = min_x; px <= max_x; ++px) {
            float fx = (float)px + 0.5f;
            float w0 = edge_fn(x1, y1, x2, y2, fx, fy);
            float w1 = edge_fn(x2, y2, x0, y0, fx, fy);
            float w2 = edge_fn(x0, y0, x1, y1, fx, fy);
            if (w0 >= -0.02f && w1 >= -0.02f && w2 >= -0.02f) {
                float z = (w0 * z0 + w1 * z1 + w2 * z2) * inv_area;
                int16_t zi = (int16_t)(z * 1000.0f);
                int idx = py * CAM_RPS_HAND_GRID + px;
                if (zi < view->z_buf[idx]) {
                    view->z_buf[idx] = zi;
                    view->pixel_buf[idx] = color_idx;
                }
            }
        }
    }
}

/* Six faces of a unit box (CCW looking from outside). */
static const uint8_t s_box_quads[6][4] = {
    {0, 1, 2, 3}, /* +Z front */
    {5, 4, 7, 6}, /* -Z back */
    {1, 5, 6, 2}, /* +X right */
    {4, 0, 3, 7}, /* -X left */
    {4, 5, 1, 0}, /* -Y top */
    {3, 2, 6, 7}, /* +Y bottom */
};

typedef struct {
    float pitch;
    float yaw;
    float cam_dist;
    float focal;
} hand_xform_t;

/* Draw one shaded 3D oriented box attached to the hand skeleton. */
static void draw_hand_box(cam_rps_view_state_t *view, const hand_xform_t *xf,
                          v3_t center, v3_t half_ext,
                          float local_rx, float local_rz,
                          uint8_t col_hi, uint8_t col_mid, uint8_t col_shade, uint8_t col_deep)
{
    static const float sx[8] = {-1, 1, 1, -1, -1, 1, 1, -1};
    static const float sy[8] = {-1, -1, 1, 1, -1, -1, 1, 1};
    static const float sz[8] = { 1,  1, 1,  1, -1, -1, -1, -1};

    v3_t world[8];
    float proj_x[8], proj_y[8], proj_z[8];

    for (int i = 0; i < 8; ++i) {
        v3_t v = {sx[i] * half_ext.x, sy[i] * half_ext.y, sz[i] * half_ext.z};
        if (local_rx != 0.0f) {
            v = v3_rot_x(v, local_rx);
        }
        if (local_rz != 0.0f) {
            v = v3_rot_z(v, local_rz);
        }
        v = v3_add(v, center);
        /* Apply whole-hand 3D throw orientation (pitch + yaw) */
        v = v3_rot_x(v, xf->pitch);
        v = v3_rot_y(v, xf->yaw);

        world[i] = v;
        float z_cam = xf->cam_dist - v.z;
        if (z_cam < 1.2f) {
            z_cam = 1.2f;
        }
        proj_x[i] = (float)CAM_RPS_HAND_GRID * 0.5f + (v.x * xf->focal) / z_cam;
        proj_y[i] = (float)CAM_RPS_HAND_GRID * 0.52f + (v.y * xf->focal) / z_cam;
        proj_z[i] = z_cam;
    }

    /* Key light from top-left-front (Y-down screen coords: front face normal points -Z) */
    const v3_t light = {0.32f, 0.45f, -0.83f};

    for (int f = 0; f < 6; ++f) {
        int i0 = s_box_quads[f][0];
        int i1 = s_box_quads[f][1];
        int i2 = s_box_quads[f][2];
        int i3 = s_box_quads[f][3];

        /* Backface cull in 2D screen space */
        float e = edge_fn(proj_x[i0], proj_y[i0], proj_x[i1], proj_y[i1], proj_x[i2], proj_y[i2]);
        if (e <= 0.0f) {
            continue;
        }

        v3_t n = v3_cross(v3_sub(world[i1], world[i0]), v3_sub(world[i2], world[i0]));
        float len = sqrtf(v3_dot(n, n));
        float lum = (len > 0.0001f) ? (v3_dot(n, light) / len) : 0.0f;

        uint8_t col = col_deep;
        if (lum > 0.45f) {
            col = col_hi;
        } else if (lum > 0.08f) {
            col = col_mid;
        } else if (lum > -0.28f) {
            col = col_shade;
        }

        raster_tri_z(view,
                     proj_x[i0], proj_y[i0], proj_z[i0],
                     proj_x[i1], proj_y[i1], proj_z[i1],
                     proj_x[i2], proj_y[i2], proj_z[i2], col);
        raster_tri_z(view,
                     proj_x[i0], proj_y[i0], proj_z[i0],
                     proj_x[i2], proj_y[i2], proj_z[i2],
                     proj_x[i3], proj_y[i3], proj_z[i3], col);
    }
}

/* Draw one articulated 2-segment 3D pixel finger (curl: 0=straight up, 1=tightly curled into fist). */
static void draw_finger_3d(cam_rps_view_state_t *view, const hand_xform_t *xf,
                           v3_t base, float length, float half_w,
                           float curl, float spread_z)
{
    /* Segment 1 (proximal phalanx): rotates forward (+Z) as curl increases */
    float ang1 = curl * 1.48f;
    float len1 = length * 0.56f;
    v3_t d1 = v3_rot_z(v3_rot_x((v3_t){0.0f, -len1 * 0.5f, 0.0f}, ang1), spread_z);
    v3_t mid = v3_add(base, v3_rot_z(v3_rot_x((v3_t){0.0f, -len1, 0.0f}, ang1), spread_z));
    draw_hand_box(view, xf, v3_add(base, d1), (v3_t){half_w, len1 * 0.54f, half_w * 0.92f},
                  ang1, spread_z, HPX_SKIN_HI, HPX_SKIN_MID, HPX_SKIN_SHADE, HPX_SKIN_DEEP);

    /* Segment 2 (distal fingertip): curls even tighter down against the palm */
    float ang2 = curl * 2.75f;
    float len2 = length * 0.48f;
    v3_t d2 = v3_rot_z(v3_rot_x((v3_t){0.0f, -len2 * 0.5f, 0.0f}, ang2), spread_z * (1.0f - curl));
    draw_hand_box(view, xf, v3_add(mid, d2), (v3_t){half_w * 0.94f, len2 * 0.54f, half_w * 0.88f},
                  ang2, spread_z * (1.0f - curl), HPX_SKIN_HI, HPX_SKIN_MID, HPX_SKIN_SHADE, HPX_SKIN_DEEP);
}

void cam_rps_view_draw_hand_3d(cam_rps_view_state_t *view, int cx, int cy,
                               app_rps_choice_t target_pose, float morph,
                               float pitch, float yaw, float thrust, int scale)
{
    if (!view || scale < 1) {
        return;
    }
    memset(view->pixel_buf, HPX_EMPTY, sizeof(view->pixel_buf));
    for (int i = 0; i < CAM_RPS_HAND_GRID * CAM_RPS_HAND_GRID; ++i) {
        view->z_buf[i] = 32000;
    }

    if (morph < 0.0f) morph = 0.0f;
    if (morph > 1.0f) morph = 1.0f;

    /* Compute per-finger target curl (0=open, 1=curled) & spread from pose */
    float t_curl[4] = {1.0f, 1.0f, 1.0f, 1.0f}; /* index, middle, ring, pinky */
    float t_spread[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float t_thumb_open = 0.0f; /* 0 = tucked across fist, 1 = fanned out */

    if (target_pose == APP_RPS_PAPER) {
        t_curl[0] = 0.0f; t_curl[1] = 0.0f; t_curl[2] = 0.0f; t_curl[3] = 0.0f;
        t_spread[0] = -0.22f; t_spread[1] = -0.06f; t_spread[2] = 0.08f; t_spread[3] = 0.24f;
        t_thumb_open = 1.0f;
    } else if (target_pose == APP_RPS_SCISSORS) {
        t_curl[0] = 0.0f; t_curl[1] = 0.0f; t_curl[2] = 1.0f; t_curl[3] = 1.0f;
        t_spread[0] = -0.28f; t_spread[1] = 0.24f; t_spread[2] = 0.0f; t_spread[3] = 0.0f;
        t_thumb_open = 0.15f;
    }

    float curl[4], spread[4];
    for (int i = 0; i < 4; ++i) {
        curl[i] = 1.0f + (t_curl[i] - 1.0f) * morph;
        spread[i] = t_spread[i] * morph;
    }
    float thumb_open = t_thumb_open * morph;

    hand_xform_t xf = {
        .pitch = pitch,
        .yaw = yaw,
        .cam_dist = 4.6f - thrust * 0.95f,
        .focal = 62.0f + thrust * 6.0f,
    };

    /* 1. Retro cyber-arcade wrist cuff & gold trim */
    draw_hand_box(view, &xf, (v3_t){0.0f, 1.08f, -0.04f}, (v3_t){0.56f, 0.28f, 0.32f},
                  0.0f, 0.0f, HPX_CUFF_HI, HPX_CUFF_MID, HPX_CUFF_DARK, HPX_CUFF_DARK);
    draw_hand_box(view, &xf, (v3_t){0.0f, 0.86f, 0.0f}, (v3_t){0.62f, 0.09f, 0.35f},
                  0.0f, 0.0f, HPX_ACCENT, HPX_ACCENT, HPX_CUFF_MID, HPX_CUFF_DARK);

    /* 2. Blocky 3D palm core */
    draw_hand_box(view, &xf, (v3_t){0.0f, 0.30f, 0.0f}, (v3_t){0.74f, 0.52f, 0.28f},
                  0.0f, 0.0f, HPX_SKIN_HI, HPX_SKIN_MID, HPX_SKIN_SHADE, HPX_SKIN_DEEP);

    /* 3. Four articulated 3D fingers (Index -> Pinky) */
    const float fx[4] = {-0.54f, -0.18f, 0.18f, 0.54f};
    const float flen[4] = {0.92f, 1.04f, 0.94f, 0.76f};
    for (int i = 0; i < 4; ++i) {
        draw_finger_3d(view, &xf, (v3_t){fx[i], -0.20f, 0.02f}, flen[i], 0.165f,
                       curl[i], spread[i]);
    }

    /* 4. Articulated 3D thumb (tucks horizontally across front when fist/scissors, fans out when paper) */
    if (thumb_open > 0.5f) {
        draw_hand_box(view, &xf, (v3_t){-0.96f, 0.18f, 0.12f}, (v3_t){0.17f, 0.42f, 0.16f},
                      0.0f, -0.78f, HPX_SKIN_HI, HPX_SKIN_MID, HPX_SKIN_SHADE, HPX_SKIN_DEEP);
    } else {
        float t_x = -0.36f - thumb_open * 0.45f;
        float t_y = 0.10f + thumb_open * 0.10f;
        float t_rz = 1.32f - thumb_open * 1.6f;
        draw_hand_box(view, &xf, (v3_t){t_x, t_y, 0.44f}, (v3_t){0.18f, 0.44f, 0.17f},
                      0.12f, t_rz, HPX_SKIN_HI, HPX_SKIN_MID, HPX_SKIN_SHADE, HPX_SKIN_DEEP);
    }

    /* 5. Crisp 1-texel dark pixel-art silhouette outline */
    for (int y = 1; y < CAM_RPS_HAND_GRID - 1; ++y) {
        for (int x = 1; x < CAM_RPS_HAND_GRID - 1; ++x) {
            int idx = y * CAM_RPS_HAND_GRID + x;
            if (view->pixel_buf[idx] == HPX_EMPTY) {
                if (view->pixel_buf[idx - 1] >= HPX_SKIN_HI ||
                    view->pixel_buf[idx + 1] >= HPX_SKIN_HI ||
                    view->pixel_buf[idx - CAM_RPS_HAND_GRID] >= HPX_SKIN_HI ||
                    view->pixel_buf[idx + CAM_RPS_HAND_GRID] >= HPX_SKIN_HI) {
                    view->pixel_buf[idx] = HPX_OUTLINE;
                }
            }
        }
    }

    /* Ground shadow underneath 3D hand */
    int shadow_w = (int)((float)(26 * scale) * (1.0f - thrust * 0.2f));
    int shadow_h = (int)((float)(5 * scale));
    DrawEllipse(cx, cy + (CAM_RPS_HAND_GRID * scale) / 2 - 4 * scale,
                (float)shadow_w, (float)shadow_h, Fade(BLACK, 0.34f));

    /* Blit chunky pixel-art runs */
    int x0 = cx - (CAM_RPS_HAND_GRID * scale) / 2;
    int y0 = cy - (CAM_RPS_HAND_GRID * scale) / 2;
    for (int py = 0; py < CAM_RPS_HAND_GRID; ++py) {
        int px = 0;
        while (px < CAM_RPS_HAND_GRID) {
            uint8_t c = view->pixel_buf[py * CAM_RPS_HAND_GRID + px];
            if (c == HPX_EMPTY) {
                ++px;
                continue;
            }
            int run = 1;
            while (px + run < CAM_RPS_HAND_GRID &&
                   view->pixel_buf[py * CAM_RPS_HAND_GRID + px + run] == c) {
                ++run;
            }
            DrawRectangle(x0 + px * scale, y0 + py * scale, run * scale, scale, s_hand_palette[c]);
            px += run;
        }
    }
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

static const char *gesture_label_ko(app_rps_choice_t c)
{
    switch (c) {
    case APP_RPS_ROCK:     return "바위";
    case APP_RPS_PAPER:    return "보";
    case APP_RPS_SCISSORS: return "가위";
    default:               return "미인식";
    }
}

static const char *gesture_label_en(app_rps_choice_t c)
{
    switch (c) {
    case APP_RPS_ROCK:     return "ROCK";
    case APP_RPS_PAPER:    return "PAPER";
    case APP_RPS_SCISSORS: return "SCISSORS";
    default:               return "NONE";
    }
}

static void spawn_sparks(cam_rps_view_state_t *view, float cx, float cy, uint8_t color_id, uint32_t seed)
{
    uint32_t rng = seed ? seed : 0x42A1C7E5U;
    for (int i = 0; i < CAM_RPS_MAX_SPARKS; ++i) {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        float ang = (float)i * (6.2831853f / (float)CAM_RPS_MAX_SPARKS) + (float)(rng & 15U) * 0.03f;
        float spd = 2.4f + (float)((rng >> 4) & 31U) * 0.16f;
        view->sparks[i] = (cam_rps_spark_t){
            .x = cx, .y = cy,
            .vx = cosf(ang) * spd, .vy = sinf(ang) * spd - 1.0f,
            .life = (uint8_t)(18U + ((rng >> 9) & 15U)),
            .max_life = 33U,
            .color_id = color_id,
        };
    }
}

void cam_rps_view_init(cam_rps_view_state_t *view)
{
    if (!view) {
        return;
    }
    memset(view, 0, sizeof(*view));
    view->preview_tex = raylib_lite_renderer_register_rgb565(
        view->preview_rgb565, CAM_RPS_PREVIEW_W, CAM_RPS_PREVIEW_H);
    view->captured_tex = raylib_lite_renderer_register_rgb565(
        view->captured_rgb565, CAM_RPS_PREVIEW_W, CAM_RPS_PREVIEW_H);
}

void cam_rps_view_shutdown(cam_rps_view_state_t *view)
{
    if (!view) {
        return;
    }
    if (view->preview_tex.id != 0U) {
        raylib_lite_renderer_unload_texture(view->preview_tex);
        view->preview_tex = (raylib_lite_renderer_texture_t){0};
    }
    if (view->captured_tex.id != 0U) {
        raylib_lite_renderer_unload_texture(view->captured_tex);
        view->captured_tex = (raylib_lite_renderer_texture_t){0};
    }
    view->preview_valid = false;
    view->captured_valid = false;
}

void cam_rps_view_reset(cam_rps_view_state_t *view)
{
    if (!view) {
        return;
    }
    view->last_reveal_seq = 0U;
    view->last_throw_seq = 0U;
    view->last_capture_seq = 0U;
    view->flash_ticks = 0;
    view->shutter_flash_ticks = 0;
    view->captured_valid = false;
    view->flash_outcome = APP_CAM_RPS_OUTCOME_NONE;
    memset(view->sparks, 0, sizeof(view->sparks));
}

void cam_rps_view_step(cam_rps_view_state_t *view, const cam_rps_snapshot_t *snap)
{
    if (!view || !snap) {
        return;
    }
    if (snap->capture_seq != view->last_capture_seq) {
        view->last_capture_seq = snap->capture_seq;
        if (snap->capture_seq == 0U) {
            view->captured_valid = false;
        } else {
            if (view->preview_valid) {
                memcpy(view->captured_rgb565, view->preview_rgb565, sizeof(view->captured_rgb565));
                view->captured_valid = true;
            } else {
                view->captured_valid = false;
            }
            view->shutter_flash_ticks = 6;
        }
    }
    if (snap->throw_seq != view->last_throw_seq) {
        view->last_throw_seq = snap->throw_seq;
        if (snap->throw_seq > 0U) {
            spawn_sparks(view, 354.0f, 224.0f, 3U, snap->tick + snap->throw_seq * 47U);
        }
    }
    if (snap->reveal_seq != view->last_reveal_seq) {
        view->last_reveal_seq = snap->reveal_seq;
        if (snap->reveal_seq > 0U) {
            view->flash_outcome = snap->last_outcome;
            view->flash_ticks = 22;
            uint8_t cid = (snap->last_outcome == APP_CAM_RPS_OUTCOME_PLAYER_WIN) ? 1U
                          : ((snap->last_outcome == APP_CAM_RPS_OUTCOME_DRAW) ? 3U : 2U);
            spawn_sparks(view, 240.0f, 220.0f, cid, snap->tick + snap->reveal_seq * 83U);
        }
    }
    if (view->flash_ticks > 0) {
        --view->flash_ticks;
    }
    if (view->shutter_flash_ticks > 0) {
        --view->shutter_flash_ticks;
    }
    for (int i = 0; i < CAM_RPS_MAX_SPARKS; ++i) {
        cam_rps_spark_t *sp = &view->sparks[i];
        if (sp->life > 0U) {
            sp->x += sp->vx;
            sp->y += sp->vy;
            sp->vy += 0.13f;
            sp->vx *= 0.96f;
            --sp->life;
        }
    }
}

static void draw_scoreboard(const cam_rps_snapshot_t *snap, int w)
{
    app_rps_lang_t lang = snap->lang;
    Rectangle bar = {62.0f, 18.0f, (float)(w - 124), 76.0f};
    DrawRectangleRounded(bar, 0.30f, 8, COL_PANEL);
    DrawRectangleRoundedLines(bar, 0.30f, 8, COL_CYAN);

    /* Player score (left) */
    draw_ui_text(lang, "나", "YOU", 114, 24, 14, false, COL_GREEN);
    char pbuf[8];
    snprintf(pbuf, sizeof(pbuf), "%u", (unsigned)snap->player_score);
    draw_ascii_centered(pbuf, 114, 44, 26, COL_TEXT_MAIN);
    for (int i = 0; i < APP_CAM_RPS_TARGET_WINS; ++i) {
        int px = 96 + i * 18;
        if (i < (int)snap->player_score) {
            DrawCircle(px, 80, 5.0f, COL_GREEN);
        } else {
            DrawCircleLines(px, 80, 5.0f, COL_GREEN);
        }
    }

    /* Center title & round */
    char ko_r[24], en_r[24];
    snprintf(ko_r, sizeof(ko_r), "카메라 R%u", (unsigned)snap->round_number);
    snprintf(en_r, sizeof(en_r), "CAM ROUND %u", (unsigned)snap->round_number);
    draw_ui_text(lang, ko_r, en_r, w / 2, 26, 15, false, COL_GOLD);
    draw_ui_text(lang, "3선승 · AI 손인식", "FIRST TO 3 · AI", w / 2, 54, 12, false, COL_TEXT_MUTED);

    /* CPU score (right) */
    draw_ascii_centered("CPU", w - 114, 26, 14, COL_RED);
    char cbuf[8];
    snprintf(cbuf, sizeof(cbuf), "%u", (unsigned)snap->cpu_score);
    draw_ascii_centered(cbuf, w - 114, 44, 26, COL_TEXT_MAIN);
    for (int i = 0; i < APP_CAM_RPS_TARGET_WINS; ++i) {
        int px = w - 132 + i * 18;
        if (i < (int)snap->cpu_score) {
            DrawCircle(px, 80, 5.0f, COL_RED);
        } else {
            DrawCircleLines(px, 80, 5.0f, COL_RED);
        }
    }
}

static const char *short_raw_label(const char *raw)
{
    if (!raw || raw[0] == '\0') {
        return "none";
    }
    if (strcmp(raw, "no_gesture") == 0) {
        return "fist";
    }
    return raw;
}

static void draw_camera_card(const cam_rps_view_state_t *view, const cam_rps_snapshot_t *snap,
                             app_cam_rps_rect_t r)
{
    app_rps_lang_t lang = snap->lang;
    bool active_window = (snap->phase == APP_CAM_RPS_PHASE_THROW);
    bool show_frozen = (snap->phase == APP_CAM_RPS_PHASE_REVEAL ||
                        snap->phase == APP_CAM_RPS_PHASE_MATCH_OVER);
    const cam_vision_reading_t *vis = show_frozen ? &snap->captured_vision : &snap->vision;

    Color border = COL_BORDER;
    if (active_window) {
        border = ((snap->tick / 4U) & 1U) ? COL_GOLD : COL_CYAN;
    } else if (show_frozen) {
        if (snap->last_outcome == APP_CAM_RPS_OUTCOME_PLAYER_WIN) border = COL_GREEN;
        else if (snap->last_outcome == APP_CAM_RPS_OUTCOME_DRAW) border = COL_GOLD;
        else border = COL_RED;
    } else if (vis->hand_detected) {
        border = COL_GREEN;
    }

    Rectangle card = {(float)r.x, (float)r.y, (float)r.width, (float)r.height};
    DrawRectangleRounded(card, 0.14f, 8, COL_PANEL_DARK);
    DrawRectangleRoundedLines(card, 0.14f, 8, border);

    /* Top label: live camera vs frozen captured snapshot */
    if (show_frozen) {
        draw_ui_text(lang, "촬영 사진", "CAPTURED PHOTO", r.x + r.width / 2, r.y + 8, 12, false, COL_GOLD);
    } else {
        draw_ui_text(lang, "카메라 (나)", "CAMERA (YOU)", r.x + r.width / 2, r.y + 8, 13, false, COL_CYAN);
    }

    /* 160x160 square live camera feed OR frozen snapshot photo */
    int pv_sz = 160;
    int pv_x = r.x + (r.width - pv_sz) / 2;
    int pv_y = r.y + 30;
    Rectangle pv_box = {(float)pv_x, (float)pv_y, (float)pv_sz, (float)pv_sz};

    bool has_tex = show_frozen ? (view->captured_valid && view->captured_tex.id != 0U)
                               : (view->preview_valid && view->preview_tex.id != 0U);
    if (has_tex) {
        raylib_lite_renderer_texture_t tex = show_frozen ? view->captured_tex : view->preview_tex;
        raylib_lite_renderer_rect_t src = {0.0f, 0.0f, (float)CAM_RPS_PREVIEW_W, (float)CAM_RPS_PREVIEW_H};
        raylib_lite_renderer_rect_t dst = {(float)pv_x, (float)pv_y, (float)pv_sz, (float)pv_sz};
        raylib_lite_renderer_draw_texture_pro(
            tex, src, dst, (raylib_lite_renderer_vec2_t){0.0f, 0.0f}, 0.0f,
            (raylib_lite_renderer_color_t){255, 255, 255, 255});
    } else {
        DrawRectangle(pv_x, pv_y, pv_sz, pv_sz, (Color){14, 22, 38, 255});
        for (int g = 32; g < pv_sz; g += 32) {
            DrawLine(pv_x + g, pv_y, pv_x + g, pv_y + pv_sz, Fade(COL_CYAN, 0.14f));
            DrawLine(pv_x, pv_y + g, pv_x + pv_sz, pv_y + g, Fade(COL_CYAN, 0.14f));
        }
        if (vis->hand_detected && vis->gesture != APP_RPS_NONE) {
            rps_view_draw_hand_icon(vis->gesture, pv_x + pv_sz / 2, pv_y + pv_sz / 2, 1.25f);
        } else {
            const char *ko_st = show_frozen ? "손 미검출"
                                : ((vis->cam_status == APP_CAM_STATUS_INITIALIZING)
                                   ? "카메라 켜는 중..." : "카메라 대기 중");
            const char *en_st = show_frozen ? "NO HAND"
                                : ((vis->cam_status == APP_CAM_STATUS_INITIALIZING)
                                   ? "CAM STARTING..." : "CAM STANDBY");
            draw_ui_text(lang, ko_st, en_st, pv_x + pv_sz / 2, pv_y + pv_sz / 2 - 12, 12, false, COL_TEXT_MUTED);
            if (vis->raw_label[0] != '\0') {
                draw_ascii_centered(vis->raw_label, pv_x + pv_sz / 2, pv_y + pv_sz / 2 + 12, 10, COL_ORANGE);
            }
        }
    }

    /* Viewfinder corner reticles */
    Color ret_col = show_frozen ? COL_GOLD : (active_window ? COL_GOLD : Fade(COL_CYAN, 0.75f));
    int b = 12;
    DrawRectangle(pv_x + 4, pv_y + 4, b, 2, ret_col);
    DrawRectangle(pv_x + 4, pv_y + 4, 2, b, ret_col);
    DrawRectangle(pv_x + pv_sz - 4 - b, pv_y + 4, b, 2, ret_col);
    DrawRectangle(pv_x + pv_sz - 6, pv_y + 4, 2, b, ret_col);
    DrawRectangle(pv_x + 4, pv_y + pv_sz - 6, b, 2, ret_col);
    DrawRectangle(pv_x + 4, pv_y + pv_sz - 4 - b, 2, b, ret_col);
    DrawRectangle(pv_x + pv_sz - 4 - b, pv_y + pv_sz - 6, b, 2, ret_col);
    DrawRectangle(pv_x + pv_sz - 6, pv_y + pv_sz - 4 - b, 2, b, ret_col);

    /* Hand bounding box overlay (works on BOTH live feed AND frozen judgement photo!) */
    if (vis->box_x2 > vis->box_x1 && vis->box_y2 > vis->box_y1) {
        int bx1 = pv_x + (int)((uint32_t)vis->box_x1 * (uint32_t)pv_sz / 1000U);
        int by1 = pv_y + (int)((uint32_t)vis->box_y1 * (uint32_t)pv_sz / 1000U);
        int bx2 = pv_x + (int)((uint32_t)vis->box_x2 * (uint32_t)pv_sz / 1000U);
        int by2 = pv_y + (int)((uint32_t)vis->box_y2 * (uint32_t)pv_sz / 1000U);
        if (bx2 - bx1 >= 6 && by2 - by1 >= 6) {
            Color box_col = vis->hand_detected ? COL_GREEN : COL_ORANGE;
            DrawRectangleLines(bx1, by1, bx2 - bx1, by2 - by1, box_col);
            DrawRectangleLines(bx1 + 1, by1 + 1, bx2 - bx1 - 2, by2 - by1 - 2, box_col);
        }
    }

    /* Overlay AI recognition diagnostic strip on frozen photo (or low-light hint live) */
    if (show_frozen) {
        DrawRectangle(pv_x + 2, pv_y + pv_sz - 22, pv_sz - 4, 20, Fade(COL_BG_TOP, 0.80f));
        char diag[36];
        if (vis->hand_detected && vis->gesture != APP_RPS_NONE) {
            snprintf(diag, sizeof(diag), "%s D:%u%% C:%u%%",
                     short_raw_label(vis->raw_label),
                     (unsigned)vis->det_score_pct, (unsigned)vis->confidence_pct);
            draw_ascii_centered(diag, pv_x + pv_sz / 2, pv_y + pv_sz - 17, 11, COL_GREEN);
        } else {
            snprintf(diag, sizeof(diag), "NONE D:%u%% L:%u",
                     (unsigned)vis->det_score_pct, (unsigned)vis->luma_avg);
            draw_ascii_centered(diag, pv_x + pv_sz / 2, pv_y + pv_sz - 17, 11, COL_ORANGE);
        }
    } else if (active_window) {
        float rem = 1.0f - (float)snap->phase_ticks / (float)APP_CAM_RPS_THROW_WINDOW_TICKS;
        if (rem < 0.0f) rem = 0.0f;
        DrawRectangle(pv_x + 4, pv_y + pv_sz - 12, pv_sz - 8, 8, COL_BG_TOP);
        Color bar_col = (rem > 0.35f) ? COL_GOLD : COL_RED;
        DrawRectangle(pv_x + 4, pv_y + pv_sz - 12, (int)((float)(pv_sz - 8) * rem), 8, bar_col);
    } else if (vis->cam_status == APP_CAM_STATUS_READY) {
        /* Tiny live brightness & detector meter strip at top of viewfinder */
        DrawRectangle(pv_x + 2, pv_y + 2, pv_sz - 4, 16, Fade(COL_BG_TOP, 0.65f));
        char live_diag[28];
        if (vis->luma_avg > 0U && vis->luma_avg < 55U) {
            snprintf(live_diag, sizeof(live_diag), "LOW LIGHT L:%u", (unsigned)vis->luma_avg);
            draw_ascii_centered(live_diag, pv_x + pv_sz / 2, pv_y + 5, 10, COL_ORANGE);
        } else {
            snprintf(live_diag, sizeof(live_diag), "D:%u%%  L:%u",
                     (unsigned)vis->det_score_pct, (unsigned)vis->luma_avg);
            draw_ascii_centered(live_diag, pv_x + pv_sz / 2, pv_y + 5, 10,
                                vis->hand_detected ? COL_GREEN : COL_TEXT_MUTED);
        }
    }

    /* Camera shutter white flash right when photo is snapped! */
    if (view->shutter_flash_ticks > 0) {
        float alpha = (float)view->shutter_flash_ticks / 6.0f;
        DrawRectangle(pv_x, pv_y, pv_sz, pv_sz, Fade(WHITE, alpha * 0.85f));
    }

    DrawRectangleLinesEx(pv_box, 2.0f, border);

    /* Bottom AI recognition status badge */
    int badge_y = r.y + r.height - 30;
    if (show_frozen) {
        if (snap->player_late) {
            draw_ui_text(lang, "늦게 냄 (미인식)", "TOO LATE (NONE)",
                         r.x + r.width / 2, badge_y + 4, 13, false, COL_RED);
        } else {
            char ko_lbl[32], en_lbl[32];
            snprintf(ko_lbl, sizeof(ko_lbl), "%s (%u%%)",
                     gesture_label_ko(snap->player_choice), (unsigned)vis->confidence_pct);
            snprintf(en_lbl, sizeof(en_lbl), "%s (%u%%)",
                     gesture_label_en(snap->player_choice), (unsigned)vis->confidence_pct);
            draw_ui_text(lang, ko_lbl, en_lbl, r.x + r.width / 2, badge_y + 4, 15, false, COL_GREEN);
        }
    } else if (vis->hand_detected && vis->gesture != APP_RPS_NONE) {
        char ko_lbl[28], en_lbl[28];
        snprintf(ko_lbl, sizeof(ko_lbl), "%s %u%%",
                 gesture_label_ko(vis->gesture), (unsigned)vis->confidence_pct);
        snprintf(en_lbl, sizeof(en_lbl), "%s %u%%",
                 gesture_label_en(vis->gesture), (unsigned)vis->confidence_pct);
        draw_ui_text(lang, ko_lbl, en_lbl, r.x + r.width / 2, badge_y + 4, 14, false, COL_GREEN);
    } else {
        draw_ui_text(lang, active_window ? "지금 내세요!" : "손을 보여주세요",
                     active_window ? "SHOW HAND NOW!" : "SHOW YOUR HAND",
                     r.x + r.width / 2, badge_y + 4, 13, false,
                     active_window ? COL_GOLD : COL_TEXT_MUTED);
    }
}

static void draw_cpu_card(cam_rps_view_state_t *view, const cam_rps_snapshot_t *snap,
                          app_cam_rps_rect_t r)
{
    app_rps_lang_t lang = snap->lang;
    Color border = COL_BORDER;
    if (snap->phase == APP_CAM_RPS_PHASE_COUNTDOWN) {
        border = COL_GOLD;
    } else if (snap->phase == APP_CAM_RPS_PHASE_THROW) {
        border = COL_ORANGE;
    } else if (snap->phase == APP_CAM_RPS_PHASE_REVEAL) {
        if (snap->last_outcome == APP_CAM_RPS_OUTCOME_CPU_WIN ||
            snap->last_outcome == APP_CAM_RPS_OUTCOME_LATE_LOSE) border = COL_RED;
        else if (snap->last_outcome == APP_CAM_RPS_OUTCOME_PLAYER_WIN) border = COL_GREEN;
        else border = COL_GOLD;
    }

    Rectangle card = {(float)r.x, (float)r.y, (float)r.width, (float)r.height};
    DrawRectangleRounded(card, 0.14f, 8, COL_PANEL_DARK);
    DrawRectangleRoundedLines(card, 0.14f, 8, border);

    draw_ui_text(lang, "CPU", "CPU", r.x + r.width / 2, r.y + 8, 13, false, COL_GOLD);

    /* Subtle retro stage backdrop behind 3D hand */
    int stage_cx = r.x + r.width / 2;
    int stage_cy = r.y + 114;
    DrawCircle(stage_cx, stage_cy, 62.0f, Fade(COL_CYAN, 0.08f));
    DrawCircleLines(stage_cx, stage_cy, 62.0f, Fade(border, 0.35f));

    app_rps_choice_t pose = (snap->phase == APP_CAM_RPS_PHASE_THROW ||
                             snap->phase == APP_CAM_RPS_PHASE_REVEAL ||
                             snap->phase == APP_CAM_RPS_PHASE_MATCH_OVER)
                            ? snap->cpu_choice : APP_RPS_ROCK;
    cam_rps_view_draw_hand_3d(view, stage_cx, stage_cy,
                              pose, snap->cpu_hand_morph,
                              snap->cpu_hand_pitch, snap->cpu_hand_yaw,
                              snap->cpu_hand_thrust, 3);

    int badge_y = r.y + r.height - 30;
    if (snap->phase == APP_CAM_RPS_PHASE_THROW ||
        snap->phase == APP_CAM_RPS_PHASE_REVEAL ||
        snap->phase == APP_CAM_RPS_PHASE_MATCH_OVER) {
        draw_ui_text(lang, gesture_label_ko(snap->cpu_choice),
                     gesture_label_en(snap->cpu_choice),
                     r.x + r.width / 2, badge_y + 4, 16, false, COL_GOLD);
    } else if (snap->phase == APP_CAM_RPS_PHASE_COUNTDOWN) {
        char ko_c[16], en_c[16];
        snprintf(ko_c, sizeof(ko_c), "준비... %u", (unsigned)snap->countdown_num);
        snprintf(en_c, sizeof(en_c), "READY... %u", (unsigned)snap->countdown_num);
        draw_ui_text(lang, ko_c, en_c, r.x + r.width / 2, badge_y + 4, 14, false, COL_GOLD);
    } else {
        draw_ui_text(lang, "대기 중", "READY", r.x + r.width / 2, badge_y + 4, 14, false, COL_TEXT_MUTED);
    }
}

static void draw_center_overlay(const cam_rps_snapshot_t *snap, int w)
{
    app_rps_lang_t lang = snap->lang;
    if (snap->phase == APP_CAM_RPS_PHASE_COUNTDOWN && snap->countdown_num >= 1U) {
        /* Big arcade countdown badge between cards */
        float beat_u = (float)(snap->phase_ticks % 30U) / 30.0f;
        float rad = 32.0f + 10.0f * (1.0f - beat_u);
        DrawCircle(w / 2, 224, rad + 4.0f, COL_BG_TOP);
        DrawCircle(w / 2, 224, rad, COL_GOLD);
        char num[4];
        snprintf(num, sizeof(num), "%u", (unsigned)snap->countdown_num);
        draw_ascii_centered(num, w / 2, 206, 38, COL_BG_TOP);
    } else if (snap->phase == APP_CAM_RPS_PHASE_THROW) {
        Rectangle pill = {(float)(w / 2 - 58), 198.0f, 116.0f, 44.0f};
        DrawRectangleRounded(pill, 0.45f, 6, COL_ORANGE);
        DrawRectangleRoundedLines(pill, 0.45f, 6, COL_TEXT_MAIN);
        draw_ui_text(lang, "보!", "SHOOT!", w / 2, lang == APP_RPS_LANG_KO ? 208 : 210, 20, true, COL_BG_TOP);
    } else if (snap->phase == APP_CAM_RPS_PHASE_REVEAL) {
        Color bg = COL_GOLD_DARK;
        Color bd = COL_GOLD;
        const char *ko = "무승부!";
        const char *en = "DRAW!";
        if (snap->last_outcome == APP_CAM_RPS_OUTCOME_PLAYER_WIN) {
            bg = COL_GREEN_DARK; bd = COL_GREEN; ko = "승리!"; en = "YOU WIN!";
        } else if (snap->last_outcome == APP_CAM_RPS_OUTCOME_CPU_WIN) {
            bg = COL_RED_DARK; bd = COL_RED; ko = "패배!"; en = "CPU WINS!";
        } else if (snap->last_outcome == APP_CAM_RPS_OUTCOME_LATE_LOSE) {
            bg = COL_RED_DARK; bd = COL_ORANGE; ko = "늦게 냄! 패배"; en = "TOO LATE! LOSE";
        }
        Rectangle banner = {(float)(w / 2 - 116), 82.0f, 232.0f, 32.0f};
        DrawRectangleRounded(banner, 0.45f, 6, bg);
        DrawRectangleRoundedLines(banner, 0.45f, 6, bd);
        draw_ui_text(lang, ko, en, w / 2, lang == APP_RPS_LANG_KO ? 87 : 90, 16, true, COL_TEXT_MAIN);
    } else if (snap->phase == APP_CAM_RPS_PHASE_MATCH_OVER) {
        bool won = (snap->player_score >= APP_CAM_RPS_TARGET_WINS);
        Rectangle banner = {(float)(w / 2 - 134), 80.0f, 268.0f, 34.0f};
        DrawRectangleRounded(banner, 0.42f, 8, won ? COL_GREEN_DARK : COL_RED_DARK);
        DrawRectangleRoundedLines(banner, 0.42f, 8, won ? COL_GREEN : COL_RED);
        draw_ui_text(lang, won ? "매치 최종 승리!" : "CPU 매치 승리",
                     won ? "MATCH VICTORY!" : "CPU WINS MATCH",
                     w / 2, lang == APP_RPS_LANG_KO ? 86 : 89, 18, true, COL_TEXT_MAIN);
    }
}

static void draw_action_button(const cam_rps_snapshot_t *snap, app_cam_rps_rect_t b)
{
    app_rps_lang_t lang = snap->lang;
    float dy = snap->start_pressed ? 3.0f : 0.0f;
    Rectangle rec = {(float)b.x, (float)b.y + dy, (float)b.width, (float)b.height};

    if (snap->phase == APP_CAM_RPS_PHASE_IDLE) {
        DrawRectangleRounded(rec, 0.38f, 8, snap->start_pressed ? COL_GREEN_DARK : COL_GREEN);
        draw_ui_text(lang, "게임 시작 (3·2·1)", "START (3-2-1)", b.x + b.width / 2,
                     (int)rec.y + (lang == APP_RPS_LANG_KO ? 14 : 17), 20, true, COL_BG_TOP);
    } else if (snap->phase == APP_CAM_RPS_PHASE_COUNTDOWN) {
        DrawRectangleRounded(rec, 0.38f, 8, COL_PANEL);
        DrawRectangleRoundedLines(rec, 0.38f, 8, COL_GOLD);
        draw_ui_text(lang, "카메라 앞에 손을 준비!", "GET YOUR HAND READY!",
                     b.x + b.width / 2, (int)rec.y + (lang == APP_RPS_LANG_KO ? 19 : 21),
                     15, false, COL_GOLD);
    } else if (snap->phase == APP_CAM_RPS_PHASE_THROW) {
        DrawRectangleRounded(rec, 0.38f, 8, COL_GOLD_DARK);
        DrawRectangleRoundedLines(rec, 0.38f, 8, COL_GOLD);
        draw_ui_text(lang, "늦지 않게 바로 내세요!", "THROW NOW OR LOSE!",
                     b.x + b.width / 2, (int)rec.y + (lang == APP_RPS_LANG_KO ? 19 : 21),
                     15, false, COL_TEXT_MAIN);
    } else if (snap->phase == APP_CAM_RPS_PHASE_REVEAL) {
        bool can_skip = (snap->phase_ticks >= APP_CAM_RPS_REVEAL_SKIP_TICKS);
        DrawRectangleRounded(rec, 0.38f, 8, can_skip ? COL_CYAN : COL_PANEL);
        draw_ui_text(lang, can_skip ? "다음 라운드" : "결과 확인 중...",
                     can_skip ? "NEXT ROUND" : "JUDGING...",
                     b.x + b.width / 2, (int)rec.y + (lang == APP_RPS_LANG_KO ? 14 : 17),
                     20, true, can_skip ? COL_BG_TOP : COL_TEXT_MUTED);
    } else {
        DrawRectangleRounded(rec, 0.38f, 8, snap->start_pressed ? COL_GREEN_DARK : COL_GREEN);
        draw_ui_text(lang, "다시 하기", "PLAY AGAIN", b.x + b.width / 2,
                     (int)rec.y + (lang == APP_RPS_LANG_KO ? 14 : 17), 20, true, COL_BG_TOP);
    }
}

static void draw_footer(const cam_rps_snapshot_t *snap, const app_cam_rps_layout_t *layout)
{
    app_rps_lang_t lang = snap->lang;

    app_cam_rps_rect_t hr = layout->home_button;
    Rectangle hbox = {(float)hr.x, (float)hr.y, (float)hr.width, (float)hr.height};
    DrawRectangleRounded(hbox, 0.48f, 6, snap->home_pressed ? COL_CYAN_DARK : COL_PANEL_DARK);
    DrawRectangleRoundedLines(hbox, 0.48f, 6, snap->home_pressed ? COL_CYAN : COL_BORDER);
    draw_ui_text(lang, "홈", "HOME", hr.x + hr.width / 2,
                 hr.y + (lang == APP_RPS_LANG_KO ? 5 : 7), 14, false, COL_TEXT_MAIN);

    app_cam_rps_rect_t rr = layout->reset_button;
    Rectangle rbox = {(float)rr.x, (float)rr.y, (float)rr.width, (float)rr.height};
    DrawRectangleRounded(rbox, 0.48f, 6, snap->reset_pressed ? COL_BORDER : COL_PANEL_DARK);
    DrawRectangleRoundedLines(rbox, 0.48f, 6, COL_BORDER);
    draw_ui_text(lang, "초기화", "RESET", rr.x + rr.width / 2,
                 rr.y + (lang == APP_RPS_LANG_KO ? 5 : 7), 14, false, COL_TEXT_MUTED);
}

void cam_rps_view_render(cam_rps_view_state_t *view, const cam_rps_snapshot_t *snap,
                         const app_cam_rps_layout_t *layout, int width, int height)
{
    DrawRectangleGradientV(0, 0, width, height, COL_BG_TOP, COL_BG_BOTTOM);

    draw_scoreboard(snap, width);
    draw_camera_card(view, snap, layout->camera_box);
    draw_cpu_card(view, snap, layout->cpu_box);

    /* Pixel-art burst sparks */
    for (int i = 0; i < CAM_RPS_MAX_SPARKS; ++i) {
        const cam_rps_spark_t *sp = &view->sparks[i];
        if (sp->life > 0U) {
            Color c = (sp->color_id == 1U) ? COL_GREEN : ((sp->color_id == 2U) ? COL_RED : COL_GOLD);
            float a = (float)sp->life / (float)sp->max_life;
            DrawRectangle((int)sp->x - 3, (int)sp->y - 3, 6, 6, Fade(c, a));
        }
    }

    draw_center_overlay(snap, width);
    draw_action_button(snap, layout->start_button);
    draw_footer(snap, layout);

    if (snap->paused) {
        DrawRectangle(0, 0, width, height, Fade(COL_BG_TOP, 0.72f));
        Rectangle card = {(float)(width / 2 - 114), (float)(height / 2 - 48), 228.0f, 96.0f};
        DrawRectangleRounded(card, 0.25f, 8, COL_PANEL);
        DrawRectangleRoundedLines(card, 0.25f, 8, COL_GOLD);
        draw_ui_text(snap->lang, "일시정지", "PAUSED", width / 2,
                     height / 2 - (snap->lang == APP_RPS_LANG_KO ? 28 : 26), 30, true, COL_GOLD);
        draw_ui_text(snap->lang, "P 키로 계속하기", "PRESS P TO RESUME", width / 2,
                     height / 2 + 13, 14, false, COL_TEXT_MUTED);
    }
}
