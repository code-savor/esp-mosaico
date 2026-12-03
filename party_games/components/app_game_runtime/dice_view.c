// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "private/dice_view.h"
#include "private/kr_font.h"
#include "raylib_lite_raylib.h"

/* Retro pixel-art arcade palette tuned for RGB565. */
static const Color COL_BG_TOP      = {13, 18, 34, 255};
static const Color COL_BG_BOTTOM   = {28, 21, 52, 255};
static const Color COL_PANEL       = {26, 34, 58, 255};
static const Color COL_PANEL_DARK  = {18, 24, 42, 255};
static const Color COL_BORDER      = {66, 84, 128, 255};
static const Color COL_TEXT_MAIN   = {246, 248, 255, 255};
static const Color COL_TEXT_MUTED  = {154, 170, 206, 255};

static const Color COL_CYAN        = {62, 196, 255, 255};
static const Color COL_CYAN_DARK   = {24, 82, 130, 255};
static const Color COL_GOLD        = {255, 210, 68, 255};
static const Color COL_GOLD_DARK   = {122, 88, 22, 255};
static const Color COL_GREEN       = {60, 228, 148, 255};
static const Color COL_GREEN_DARK  = {20, 96, 68, 255};
static const Color COL_CORAL       = {255, 96, 114, 255};
static const Color COL_PURPLE      = {172, 118, 255, 255};

/* Pixel-art 3D cube palette indices */
enum {
    PX_EMPTY = 0,
    PX_OUTLINE = 1,
    PX_FACE_BRIGHT = 2,
    PX_FACE_MID = 3,
    PX_FACE_SHADE = 4,
    PX_FACE_DARK = 5,
    PX_EDGE_HI = 6,
    PX_PIP_DARK = 7,
    PX_PIP_RED = 8,
};

static const Color s_cube_palette[9] = {
    [PX_EMPTY]       = {0, 0, 0, 0},
    [PX_OUTLINE]     = {16, 20, 36, 255},
    [PX_FACE_BRIGHT] = {252, 248, 236, 255},
    [PX_FACE_MID]    = {232, 224, 206, 255},
    [PX_FACE_SHADE]  = {194, 188, 178, 255},
    [PX_FACE_DARK]   = {148, 148, 158, 255},
    [PX_EDGE_HI]     = {255, 255, 252, 255},
    [PX_PIP_DARK]    = {30, 36, 58, 255},
    [PX_PIP_RED]     = {232, 54, 72, 255},
};

typedef struct {
    float x, y, z;
} vec3_t;

typedef struct {
    float x, y;
} vec2_t;

typedef struct {
    uint8_t value;
    vec3_t normal;
    vec3_t u_axis;
    vec3_t v_axis;
} cube_face_def_t;

/* Opposite faces sum to 7; right-handed local axes per face. */
static const cube_face_def_t s_faces[6] = {
    {1, { 0,  0,  1}, { 1,  0,  0}, { 0,  1,  0}},
    {6, { 0,  0, -1}, {-1,  0,  0}, { 0,  1,  0}},
    {2, { 1,  0,  0}, { 0,  0, -1}, { 0,  1,  0}},
    {5, {-1,  0,  0}, { 0,  0,  1}, { 0,  1,  0}},
    {3, { 0,  1,  0}, { 1,  0,  0}, { 0,  0, -1}},
    {4, { 0, -1,  0}, { 1,  0,  0}, { 0,  0,  1}},
};

static vec3_t rotate_xyz(vec3_t p, float rx, float ry, float rz)
{
    float cx = cosf(rx), sx = sinf(rx);
    float y1 = p.y * cx - p.z * sx;
    float z1 = p.y * sx + p.z * cx;
    float x1 = p.x;

    float cy = cosf(ry), sy = sinf(ry);
    float x2 = x1 * cy + z1 * sy;
    float z2 = -x1 * sy + z1 * cy;
    float y2 = y1;

    float cz = cosf(rz), sz = sinf(rz);
    return (vec3_t) {
        .x = x2 * cz - y2 * sz,
        .y = x2 * sz + y2 * cz,
        .z = z2,
    };
}

static vec2_t project_to_grid(vec3_t p, float half_grid, float focal, float cam_dist)
{
    float denom = cam_dist - p.z;
    if (denom < 0.8f) {
        denom = 0.8f;
    }
    float inv = focal / denom;
    return (vec2_t) {
        .x = half_grid + p.x * inv,
        .y = half_grid - p.y * inv,
    };
}

static float edge_fn(vec2_t a, vec2_t b, float px, float py)
{
    return (px - a.x) * (b.y - a.y) - (py - a.y) * (b.x - a.x);
}

static void raster_tri(uint8_t *buf, int grid, vec2_t a, vec2_t b, vec2_t c, uint8_t col)
{
    float area = edge_fn(a, b, c.x, c.y);
    if (fabsf(area) < 0.001f) {
        return;
    }
    if (area < 0.0f) {
        vec2_t tmp = b;
        b = c;
        c = tmp;
    }
    int min_x = (int)floorf(fminf(a.x, fminf(b.x, c.x)));
    int max_x = (int)ceilf(fmaxf(a.x, fmaxf(b.x, c.x)));
    int min_y = (int)floorf(fminf(a.y, fminf(b.y, c.y)));
    int max_y = (int)ceilf(fmaxf(a.y, fmaxf(b.y, c.y)));
    if (min_x < 1) min_x = 1;
    if (min_y < 1) min_y = 1;
    if (max_x > grid - 2) max_x = grid - 2;
    if (max_y > grid - 2) max_y = grid - 2;

    for (int y = min_y; y <= max_y; ++y) {
        float py = (float)y + 0.5f;
        for (int x = min_x; x <= max_x; ++x) {
            float px = (float)x + 0.5f;
            if (edge_fn(a, b, px, py) >= -0.01f &&
                edge_fn(b, c, px, py) >= -0.01f &&
                edge_fn(c, a, px, py) >= -0.01f) {
                buf[y * grid + x] = col;
            }
        }
    }
}

static void raster_disc(uint8_t *buf, int grid, float cx, float cy, float radius, uint8_t col)
{
    int min_x = (int)floorf(cx - radius);
    int max_x = (int)ceilf(cx + radius);
    int min_y = (int)floorf(cy - radius);
    int max_y = (int)ceilf(cy + radius);
    if (min_x < 1) min_x = 1;
    if (min_y < 1) min_y = 1;
    if (max_x > grid - 2) max_x = grid - 2;
    if (max_y > grid - 2) max_y = grid - 2;
    float r2 = radius * radius;
    for (int y = min_y; y <= max_y; ++y) {
        float dy = ((float)y + 0.5f) - cy;
        for (int x = min_x; x <= max_x; ++x) {
            float dx = ((float)x + 0.5f) - cx;
            if (dx * dx + dy * dy <= r2) {
                buf[y * grid + x] = col;
            }
        }
    }
}

static void get_pip_uvs(uint8_t face, float out_u[6], float out_v[6], int *out_count)
{
    const float d = 0.48f;
    switch (face) {
    case 1:
        out_u[0] = 0.0f; out_v[0] = 0.0f; *out_count = 1; break;
    case 2:
        out_u[0] = -d; out_v[0] = -d; out_u[1] = d; out_v[1] = d; *out_count = 2; break;
    case 3:
        out_u[0] = -d; out_v[0] = -d; out_u[1] = 0.0f; out_v[1] = 0.0f;
        out_u[2] = d; out_v[2] = d; *out_count = 3; break;
    case 4:
        out_u[0] = -d; out_v[0] = -d; out_u[1] = d; out_v[1] = -d;
        out_u[2] = -d; out_v[2] = d;  out_u[3] = d; out_v[3] = d; *out_count = 4; break;
    case 5:
        out_u[0] = -d; out_v[0] = -d; out_u[1] = d; out_v[1] = -d;
        out_u[2] = 0.0f; out_v[2] = 0.0f;
        out_u[3] = -d; out_v[3] = d;  out_u[4] = d; out_v[4] = d; *out_count = 5; break;
    case 6:
        out_u[0] = -d; out_v[0] = -d;   out_u[1] = d; out_v[1] = -d;
        out_u[2] = -d; out_v[2] = 0.0f; out_u[3] = d; out_v[3] = 0.0f;
        out_u[4] = -d; out_v[4] = d;    out_u[5] = d; out_v[5] = d; *out_count = 6; break;
    default:
        *out_count = 0; break;
    }
}

static void draw_pixel_cube_3d(dice_view_state_t *view, int screen_cx, int screen_cy,
                               float rx, float ry, float rz, float bounce, int scale)
{
    const int G = DICE_VIEW_GRID;
    uint8_t *buf = view->pixel_buf;
    memset(buf, PX_EMPTY, (size_t)(G * G));

    /* Isometric-inspired viewing tilt so landed faces always show 3D top & side depth. */
    const float cam_rx = 0.34f;
    const float cam_ry = -0.32f;
    const float cam_dist = 4.8f;
    const float focal = 52.0f;
    const float half = (float)G * 0.5f;

    /* Normalized directional light from upper-left-front */
    const vec3_t light = {-0.38f, 0.58f, 0.72f};

    /* Compute transformed normals and sort visible faces back-to-front (painter's order). */
    vec3_t fn[6], fu[6], fv[6];
    int order[6];
    int vis_count = 0;
    for (int f = 0; f < 6; ++f) {
        const cube_face_def_t *fd = &s_faces[f];
        fn[f] = rotate_xyz(rotate_xyz(fd->normal, rx, ry, rz), cam_rx, cam_ry, 0.0f);
        fu[f] = rotate_xyz(rotate_xyz(fd->u_axis, rx, ry, rz), cam_rx, cam_ry, 0.0f);
        fv[f] = rotate_xyz(rotate_xyz(fd->v_axis, rx, ry, rz), cam_rx, cam_ry, 0.0f);
        float view_dot = -fn[f].x * fn[f].x - fn[f].y * fn[f].y + (cam_dist - fn[f].z) * fn[f].z;
        if (view_dot > 0.02f) {
            order[vis_count++] = f;
        }
    }
    for (int i = 0; i < vis_count; ++i) {
        for (int j = i + 1; j < vis_count; ++j) {
            if (fn[order[j]].z < fn[order[i]].z) {
                int tmp = order[i];
                order[i] = order[j];
                order[j] = tmp;
            }
        }
    }

    for (int k = 0; k < vis_count; ++k) {
        int f = order[k];
        const cube_face_def_t *fd = &s_faces[f];
        vec3_t n = fn[f];
        vec3_t u = fu[f];
        vec3_t v = fv[f];

        float lum = n.x * light.x + n.y * light.y + n.z * light.z;
        uint8_t shade = (lum > 0.72f) ? PX_FACE_BRIGHT :
                        ((lum > 0.42f) ? PX_FACE_MID :
                         ((lum > 0.14f) ? PX_FACE_SHADE : PX_FACE_DARK));

        vec3_t c0 = {n.x - u.x - v.x, n.y - u.y - v.y, n.z - u.z - v.z};
        vec3_t c1 = {n.x + u.x - v.x, n.y + u.y - v.y, n.z + u.z - v.z};
        vec3_t c2 = {n.x + u.x + v.x, n.y + u.y + v.y, n.z + u.z + v.z};
        vec3_t c3 = {n.x - u.x + v.x, n.y - u.y + v.y, n.z - u.z + v.z};

        vec2_t p0 = project_to_grid(c0, half, focal, cam_dist);
        vec2_t p1 = project_to_grid(c1, half, focal, cam_dist);
        vec2_t p2 = project_to_grid(c2, half, focal, cam_dist);
        vec2_t p3 = project_to_grid(c3, half, focal, cam_dist);

        raster_tri(buf, G, p0, p1, p2, shade);
        raster_tri(buf, G, p0, p2, p3, shade);

        /* Project 3D pips onto the visible face */
        float pu[6], pv[6];
        int pcount = 0;
        get_pip_uvs(fd->value, pu, pv, &pcount);
        float foreshorten = fmaxf(0.45f, sqrtf(fmaxf(0.1f, n.z)));
        float base_r = (fd->value == 1U) ? 3.5f : 2.15f;
        uint8_t pip_col = (fd->value == 1U) ? PX_PIP_RED : PX_PIP_DARK;

        for (int i = 0; i < pcount; ++i) {
            vec3_t pos = {
                n.x * 1.01f + u.x * pu[i] + v.x * pv[i],
                n.y * 1.01f + u.y * pu[i] + v.y * pv[i],
                n.z * 1.01f + u.z * pu[i] + v.z * pv[i],
            };
            vec2_t pp = project_to_grid(pos, half, focal, cam_dist);
            raster_disc(buf, G, pp.x, pp.y, base_r * foreshorten, pip_col);
        }
    }

    /* Chunky 1-texel dark pixel outline around silhouette */
    for (int y = 1; y < G - 1; ++y) {
        for (int x = 1; x < G - 1; ++x) {
            int idx = y * G + x;
            if (buf[idx] != PX_EMPTY) {
                continue;
            }
            if (buf[idx - 1] >= PX_FACE_BRIGHT || buf[idx + 1] >= PX_FACE_BRIGHT ||
                buf[idx - G] >= PX_FACE_BRIGHT || buf[idx + G] >= PX_FACE_BRIGHT) {
                buf[idx] = PX_OUTLINE;
            }
        }
    }

    /* Pixelated shadow ellipse below the bouncing cube */
    int lift_px = (int)(bounce * 36.0f);
    float shadow_rx = (float)(G * scale) * (0.31f - bounce * 0.08f);
    float shadow_ry = 9.0f - bounce * 3.0f;
    DrawEllipse(screen_cx, screen_cy + (G * scale) / 2 - 14, shadow_rx, shadow_ry,
                Fade(COL_BG_TOP, 0.65f));

    /* Blit 56x56 grid using horizontal run-length DrawRectangle for maximum speed */
    int x0 = screen_cx - (G * scale) / 2;
    int y0 = screen_cy - (G * scale) / 2 - lift_px;
    for (int y = 0; y < G; ++y) {
        int x = 0;
        while (x < G) {
            uint8_t col = buf[y * G + x];
            if (col == PX_EMPTY) {
                ++x;
                continue;
            }
            int run = 1;
            while (x + run < G && buf[y * G + x + run] == col) {
                ++run;
            }
            DrawRectangle(x0 + x * scale, y0 + y * scale, run * scale, scale, s_cube_palette[col]);
            x += run;
        }
    }
}

/* Mini pixel-art 2D die face icon for summary scoreboard cards. */
static void draw_mini_die_face(int cx, int cy, int size, uint8_t face, bool winner)
{
    int half = size / 2;
    Rectangle outer = {(float)(cx - half), (float)(cy - half), (float)size, (float)size};
    DrawRectangleRounded(outer, 0.25f, 4, winner ? COL_GOLD : s_cube_palette[PX_FACE_BRIGHT]);
    DrawRectangleRoundedLines(outer, 0.25f, 4, winner ? COL_TEXT_MAIN : s_cube_palette[PX_OUTLINE]);

    float pu[6], pv[6];
    int count = 0;
    get_pip_uvs(face, pu, pv, &count);
    Color pip = (face == 1U) ? s_cube_palette[PX_PIP_RED] : s_cube_palette[PX_PIP_DARK];
    float pr = (face == 1U) ? (float)size * 0.14f : (float)size * 0.095f;
    for (int i = 0; i < count; ++i) {
        int px = cx + (int)(pu[i] * (float)half * 1.15f);
        int py = cy + (int)(pv[i] * (float)half * 1.15f);
        DrawCircle(px, py, pr, pip);
    }
}

static void draw_ascii_centered(const char *text, int cx, int y, int font_size, Color color)
{
    int tw = MeasureText(text, font_size);
    DrawText(text, cx - tw / 2, y, font_size, color);
}

static void draw_ui_text(app_dice_lang_t lang, const char *ko_text, const char *en_text,
                         int cx, int y, int en_size, bool ko_large, Color color)
{
    if (lang == APP_DICE_LANG_KO) {
        kr_font_draw_centered(ko_text, cx, y, ko_large, color);
    } else {
        draw_ascii_centered(en_text, cx, y, en_size, color);
    }
}

static const char *result_caption(uint8_t face, app_dice_lang_t lang)
{
    if (lang == APP_DICE_LANG_KO) {
        switch (face) {
        case 1: return "앗, 1점! 다음엔 더 높게!";
        case 2: return "2점! 조금 아쉽네요";
        case 3: return "3점! 딱 중간이네요";
        case 4: return "4점! 꽤 좋은 점수!";
        case 5: return "5점! 아주 높아요!";
        case 6: return "6점! 대박 최고점!";
        default: return "";
        }
    }
    switch (face) {
    case 1: return "OOPS! ROLLED A 1!";
    case 2: return "ROLLED 2 - PLAY ON!";
    case 3: return "SOLID 3 - RIGHT IN THE MIDDLE";
    case 4: return "NICE 4 - GOOD ROLL!";
    case 5: return "AWESOME 5 - HIGH SCORE!";
    case 6: return "JACKPOT 6! MAX ROLL!";
    default: return "";
    }
}

static Color face_accent_color(uint8_t face)
{
    switch (face) {
    case 1: return COL_CORAL;
    case 2: return COL_TEXT_MUTED;
    case 3: return COL_CYAN;
    case 4: return COL_GREEN;
    case 5: return COL_PURPLE;
    case 6: return COL_GOLD;
    default: return COL_CYAN;
    }
}

void dice_view_reset(dice_view_state_t *view)
{
    if (view) {
        memset(view, 0, sizeof(*view));
    }
}

static void spawn_sparks(dice_view_state_t *view, float cx, float cy, uint8_t color_id, uint32_t seed)
{
    uint32_t rng = seed ? seed : 0x2468ACE1U;
    for (int i = 0; i < DICE_VIEW_MAX_SPARKS; ++i) {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        float ang = (float)i * (6.2831853f / (float)DICE_VIEW_MAX_SPARKS) +
                    (float)(rng & 15U) * 0.02f;
        float spd = 2.0f + (float)((rng >> 4) & 31U) * 0.16f;
        view->sparks[i] = (dice_spark_t) {
            .x = cx, .y = cy,
            .vx = cosf(ang) * spd,
            .vy = sinf(ang) * spd - 1.4f,
            .life = (uint8_t)(22U + ((rng >> 9) & 15U)),
            .max_life = 37U,
            .color_id = color_id,
        };
    }
}

void dice_view_step(dice_view_state_t *view, const dice_snapshot_t *snap)
{
    if (!view || !snap) {
        return;
    }
    float arena_cy = 256.0f + (240.0f - 256.0f) * snap->arena_expand;
    if (snap->result_seq != view->last_result_seq) {
        view->last_result_seq = snap->result_seq;
        if (snap->result_seq > 0U) {
            view->last_face = snap->active_face;
            view->flash_ticks = 20;
            uint8_t cid = (snap->active_face >= 5U) ? 1U : ((snap->active_face <= 2U) ? 2U : 3U);
            spawn_sparks(view, 240.0f, 224.0f, cid, snap->tick + snap->result_seq * 73U);
        }
    } else if (snap->wall_hit_seq != view->last_wall_hit_seq) {
        view->last_wall_hit_seq = snap->wall_hit_seq;
        if (snap->wall_hit_seq > 0U) {
            spawn_sparks(view, 240.0f + snap->wall_hit_x, arena_cy + snap->wall_hit_y,
                         1U, snap->tick + snap->wall_hit_seq * 41U);
        }
    } else if (snap->roll_flip_seq != view->last_flip_seq) {
        view->last_flip_seq = snap->roll_flip_seq;
        if (snap->roll_flip_seq > 0U) {
            spawn_sparks(view, 240.0f + snap->pos_x, arena_cy + snap->pos_y + 28.0f,
                         3U, snap->tick + snap->roll_flip_seq * 29U);
        }
    }
    if (view->flash_ticks > 0) {
        --view->flash_ticks;
    }
    for (int i = 0; i < DICE_VIEW_MAX_SPARKS; ++i) {
        dice_spark_t *sp = &view->sparks[i];
        if (sp->life > 0U) {
            sp->x += sp->vx;
            sp->y += sp->vy;
            sp->vy += 0.14f;
            sp->vx *= 0.96f;
            --sp->life;
        }
    }
}

static void draw_footer(const dice_snapshot_t *snap, const app_dice_layout_t *layout,
                        bool show_setup_btn, int w)
{
    app_dice_lang_t lang = snap->lang;

    app_dice_rect_t hr = layout->home_button;
    if (!show_setup_btn) {
        hr.x = (w - hr.width) / 2;
    }
    Rectangle hbox = {(float)hr.x, (float)hr.y, (float)hr.width, (float)hr.height};
    DrawRectangleRounded(hbox, 0.48f, 6, snap->home_pressed ? COL_CYAN_DARK : COL_PANEL_DARK);
    DrawRectangleRoundedLines(hbox, 0.48f, 6, snap->home_pressed ? COL_CYAN : COL_BORDER);
    draw_ui_text(lang, "홈", "HOME", hr.x + hr.width / 2,
                 hr.y + (lang == APP_DICE_LANG_KO ? 5 : 7), 14, false, COL_TEXT_MAIN);

    if (show_setup_btn) {
        app_dice_rect_t sr = layout->setup_footer_btn;
        Rectangle sbox = {(float)sr.x, (float)sr.y, (float)sr.width, (float)sr.height};
        DrawRectangleRounded(sbox, 0.48f, 6, snap->setup_btn_pressed ? COL_BORDER : COL_PANEL_DARK);
        DrawRectangleRoundedLines(sbox, 0.48f, 6, COL_BORDER);
        draw_ui_text(lang, "인원 선택", "SETUP", sr.x + sr.width / 2,
                     sr.y + (lang == APP_DICE_LANG_KO ? 5 : 7), 14, false, COL_TEXT_MUTED);
    }
}

static void draw_setup_screen(dice_view_state_t *view, const dice_snapshot_t *snap,
                              const app_dice_layout_t *layout, int w)
{
    app_dice_lang_t lang = snap->lang;

    /* Title card */
    Rectangle header = {66.0f, 22.0f, (float)(w - 132), 68.0f};
    DrawRectangleRounded(header, 0.34f, 8, COL_PANEL);
    DrawRectangleRoundedLines(header, 0.34f, 8, COL_CYAN);
    draw_ui_text(lang, "주사위 배틀", "3D PIXEL DICE", w / 2,
                 lang == APP_DICE_LANG_KO ? 29 : 31, 24, true, COL_GOLD);
    draw_ui_text(lang, "인원을 선택하세요 (1~8명)", "SELECT PLAYERS (1-8)", w / 2,
                 62, 13, false, COL_TEXT_MUTED);

    /* Live rotating 3D pixel-art showcase die */
    draw_pixel_cube_3d(view, w / 2, 182, snap->rot_x, snap->rot_y, snap->rot_z,
                       snap->bounce_height, 3);

    /* Player count selector (-  N  +) */
    app_dice_rect_t mb = layout->minus_button;
    app_dice_rect_t pb = layout->plus_button;
    bool can_dec = (snap->player_count > APP_DICE_MIN_PLAYERS);
    bool can_inc = (snap->player_count < APP_DICE_MAX_PLAYERS);

    Rectangle mrec = {(float)mb.x, (float)mb.y + (snap->minus_pressed ? 3.0f : 0.0f),
                      (float)mb.width, (float)mb.height};
    DrawRectangleRounded(mrec, 0.32f, 6, snap->minus_pressed ? COL_CYAN : COL_PANEL);
    DrawRectangleRoundedLines(mrec, 0.32f, 6, can_dec ? COL_CYAN : COL_BORDER);
    draw_ascii_centered("-", mb.x + mb.width / 2, (int)mrec.y + 14, 36,
                        can_dec ? (snap->minus_pressed ? COL_BG_TOP : COL_TEXT_MAIN) : COL_BORDER);

    Rectangle prec = {(float)pb.x, (float)pb.y + (snap->plus_pressed ? 3.0f : 0.0f),
                      (float)pb.width, (float)pb.height};
    DrawRectangleRounded(prec, 0.32f, 6, snap->plus_pressed ? COL_CYAN : COL_PANEL);
    DrawRectangleRoundedLines(prec, 0.32f, 6, can_inc ? COL_CYAN : COL_BORDER);
    draw_ascii_centered("+", pb.x + pb.width / 2, (int)prec.y + 14, 36,
                        can_inc ? (snap->plus_pressed ? COL_BG_TOP : COL_TEXT_MAIN) : COL_BORDER);

    Rectangle count_box = {152.0f, 274.0f, 176.0f, 64.0f};
    DrawRectangleRounded(count_box, 0.28f, 6, COL_PANEL_DARK);
    DrawRectangleRoundedLines(count_box, 0.28f, 6, COL_GOLD);

    char ko_cnt[20], en_cnt[20];
    snprintf(ko_cnt, sizeof(ko_cnt), "%u명", (unsigned)snap->player_count);
    snprintf(en_cnt, sizeof(en_cnt), "%u PLAYERS", (unsigned)snap->player_count);
    if (snap->player_count == 1U) {
        snprintf(en_cnt, sizeof(en_cnt), "1 PLAYER");
    }
    draw_ui_text(lang, ko_cnt, en_cnt, w / 2, lang == APP_DICE_LANG_KO ? 293 : 295,
                 22, true, COL_TEXT_MAIN);

    /* 1..8 player indicator pips */
    for (int i = 0; i < APP_DICE_MAX_PLAYERS; ++i) {
        int px = w / 2 - 56 + i * 16;
        bool active = (i < (int)snap->player_count);
        DrawRectangle(px - 4, 344, 8, 8, active ? COL_GOLD : COL_PANEL);
        DrawRectangleLines(px - 4, 344, 8, 8, active ? COL_GOLD : COL_BORDER);
    }

    /* START GAME button */
    app_dice_rect_t sb = layout->start_button;
    float sdy = snap->start_pressed ? 3.0f : 0.0f;
    Rectangle srec = {(float)sb.x, (float)sb.y + sdy, (float)sb.width, (float)sb.height};
    DrawRectangleRounded(srec, 0.38f, 8, snap->start_pressed ? COL_GREEN_DARK : COL_GREEN);
    draw_ui_text(lang, "게임 시작", "START GAME", sb.x + sb.width / 2,
                 (int)srec.y + (lang == APP_DICE_LANG_KO ? 16 : 18), 22, true, COL_BG_TOP);

    draw_footer(snap, layout, false, w);
}

static void draw_player_strip(const dice_snapshot_t *snap, int w)
{
    int count = (int)snap->player_count;
    int cols = (count <= 4) ? count : 4;
    int rows = (count <= 4) ? 1 : 2;
    int bar_w = w - 128;
    int gap = 6;
    int cell_w = (bar_w - gap * (cols - 1)) / cols;
    int cell_h = (rows == 1) ? 54 : 34;
    int y0 = (rows == 1) ? 26 : 18;
    int x0 = (w - (cell_w * cols + gap * (cols - 1))) / 2;

    for (int i = 0; i < count; ++i) {
        int r = i / 4;
        int c = i % 4;
        int row_cols = (r == 0 && rows == 2) ? 4 : (count - r * 4);
        int row_x0 = (r == 1) ? (w - (cell_w * row_cols + gap * (row_cols - 1))) / 2 : x0;
        int cx = row_x0 + c * (cell_w + gap);
        int cy = y0 + r * (cell_h + 6);

        bool is_curr = ((uint8_t)i == snap->current_player);
        bool is_lead = (snap->highest_roll > 0U && ((snap->winner_mask >> i) & 1U));
        uint8_t roll = snap->player_rolls[i];

        Rectangle box = {(float)cx, (float)cy, (float)cell_w, (float)cell_h};
        Color bg = is_curr ? COL_CYAN_DARK : (is_lead ? COL_GOLD_DARK : COL_PANEL);
        Color brd = is_curr ? COL_CYAN : (is_lead ? COL_GOLD : COL_BORDER);
        DrawRectangleRounded(box, 0.30f, 6, bg);
        DrawRectangleRoundedLines(box, 0.30f, 6, brd);

        char txt[16];
        if (rows == 1) {
            snprintf(txt, sizeof(txt), "P%d", i + 1);
            draw_ascii_centered(txt, cx + cell_w / 2, cy + 6, 14,
                                is_curr ? COL_CYAN : COL_TEXT_MUTED);
            if (roll > 0U) {
                snprintf(txt, sizeof(txt), "%u", (unsigned)roll);
                draw_ascii_centered(txt, cx + cell_w / 2, cy + 24, 24,
                                    is_lead ? COL_GOLD : COL_TEXT_MAIN);
            } else {
                draw_ascii_centered("-", cx + cell_w / 2, cy + 24, 22, COL_BORDER);
            }
        } else {
            if (roll > 0U) {
                snprintf(txt, sizeof(txt), "P%d:%u", i + 1, (unsigned)roll);
            } else {
                snprintf(txt, sizeof(txt), "P%d:-", i + 1);
            }
            draw_ascii_centered(txt, cx + cell_w / 2, cy + 9, 16,
                                is_lead ? COL_GOLD : (is_curr ? COL_TEXT_MAIN : COL_TEXT_MUTED));
        }
    }
}

static void draw_turn_screen(dice_view_state_t *view, const dice_snapshot_t *snap,
                             const app_dice_layout_t *layout, int w)
{
    app_dice_lang_t lang = snap->lang;
    float exp = snap->arena_expand;
    bool is_result = (snap->phase == APP_DICE_PHASE_RESULT);
    bool hide_chrome = (exp > 0.72f);

    /* Top player bar glides away as arena expands to full screen */
    if (!hide_chrome) {
        draw_player_strip(snap, w);
    }

    /* Interpolate arena bounds smoothly between framed view and full 480x480 screen! */
    float norm_x = 26.0f;
    float norm_y = 98.0f;
    float norm_w = (float)(w - 52);
    float norm_h = is_result ? 258.0f : 328.0f;

    float full_x = 4.0f;
    float full_y = 4.0f;
    float full_w = (float)(w - 8);
    float full_h = (float)(w - 8);

    Rectangle arena = {
        norm_x + (full_x - norm_x) * exp,
        norm_y + (full_y - norm_y) * exp,
        norm_w + (full_w - norm_w) * exp,
        norm_h + (full_h - norm_h) * exp,
    };
    float roundness = 0.12f * (1.0f - exp) + 0.24f * exp;
    DrawRectangleRounded(arena, roundness, 8, COL_PANEL_DARK);
    Color border = (snap->phase == APP_DICE_PHASE_SHAKING) ? COL_GOLD :
                   ((snap->phase == APP_DICE_PHASE_ROLLING) ? COL_CYAN :
                    (is_result ? face_accent_color(snap->active_face) : COL_BORDER));
    DrawRectangleRoundedLines(arena, roundness, 8, border);
    if (snap->phase == APP_DICE_PHASE_SHAKING || snap->phase == APP_DICE_PHASE_ROLLING) {
        Rectangle inner = {arena.x + 3.0f, arena.y + 3.0f, arena.width - 6.0f, arena.height - 6.0f};
        DrawRectangleRoundedLines(inner, roundness, 6, Fade(border, 0.55f));
    }

    /* Turn label stays crisp inside safe top zone even at full-screen expansion */
    int turn_y = (int)(108.0f + (26.0f - 108.0f) * exp);
    char ko_turn[36], en_turn[36];
    snprintf(ko_turn, sizeof(ko_turn), "%u번 플레이어 차례", (unsigned)(snap->current_player + 1U));
    snprintf(en_turn, sizeof(en_turn), "PLAYER %u TURN", (unsigned)(snap->current_player + 1U));
    draw_ui_text(lang, ko_turn, en_turn, w / 2, turn_y, 16, false, COL_CYAN);

    /* Subtle pixel corner markers inside the dice tray */
    if (!is_result) {
        int m_x = (int)(38.0f + (56.0f - 38.0f) * exp);
        int m_top = (int)(134.0f + (58.0f - 134.0f) * exp);
        int m_bot = (int)(376.0f + (420.0f - 376.0f) * exp);
        DrawRectangle(m_x, m_top, 10, 2, COL_BORDER);
        DrawRectangle(m_x, m_top, 2, 10, COL_BORDER);
        DrawRectangle(w - m_x - 10, m_top, 10, 2, COL_BORDER);
        DrawRectangle(w - m_x - 2, m_top, 2, 10, COL_BORDER);
        DrawRectangle(m_x, m_bot, 10, 2, COL_BORDER);
        DrawRectangle(m_x, m_bot - 8, 2, 10, COL_BORDER);
        DrawRectangle(w - m_x - 10, m_bot, 10, 2, COL_BORDER);
        DrawRectangle(w - m_x - 2, m_bot - 8, 2, 10, COL_BORDER);
    }

    /* Chunky pixel-art 3D cube bouncing across the expanded arena! */
    float norm_cy = is_result ? 222.0f : 256.0f;
    int cube_cx = w / 2 + (int)snap->pos_x;
    int cube_cy = (int)(norm_cy + (240.0f - norm_cy) * exp) + (int)snap->pos_y;
    int cube_scale = (snap->phase == APP_DICE_PHASE_SHAKING) ? 2 : DICE_VIEW_PIXEL_SCALE;
    draw_pixel_cube_3d(view, cube_cx, cube_cy,
                       snap->rot_x, snap->rot_y, snap->rot_z,
                       snap->bounce_height, cube_scale);

    /* Pixel confetti, wall-impact & face-flip sparks */
    for (int i = 0; i < DICE_VIEW_MAX_SPARKS; ++i) {
        const dice_spark_t *sp = &view->sparks[i];
        if (sp->life == 0U) {
            continue;
        }
        Color sc = (sp->color_id == 1U) ? COL_GOLD :
                   ((sp->color_id == 2U) ? COL_CORAL : COL_CYAN);
        float a = (float)sp->life / (float)sp->max_life;
        int sz = (a > 0.5f) ? 6 : 4;
        DrawRectangle((int)sp->x - sz / 2, (int)sp->y - sz / 2, sz, sz, Fade(sc, a));
    }

    /* Status prompt / shake meter / deceleration indicator inside safe bottom band */
    int prompt_y = (int)(384.0f + (424.0f - 384.0f) * exp);
    if (snap->phase == APP_DICE_PHASE_READY) {
        draw_ui_text(lang, "모자이코를 흔들어주세요!", "SHAKE MOSAICO TO ROLL!",
                     w / 2, prompt_y, 17, false, COL_GOLD);
        int bar_w = 180;
        int filled = (int)(snap->shake_level * (float)bar_w);
        DrawRectangle(w / 2 - bar_w / 2, prompt_y + 24, bar_w, 8, COL_PANEL);
        if (filled > 0) {
            DrawRectangle(w / 2 - bar_w / 2, prompt_y + 24, filled, 8, COL_CYAN);
        }
        DrawRectangleLines(w / 2 - bar_w / 2, prompt_y + 24, bar_w, 8, COL_BORDER);
    } else if (snap->phase == APP_DICE_PHASE_SHAKING) {
        draw_ui_text(lang, "흔드는 중... 멈추면 굴러요!", "SHAKING... STOP TO ROLL!",
                     w / 2, prompt_y - 2, 16, false, COL_GOLD);
        int bar_w = 200;
        int filled = (int)(snap->shake_level * (float)bar_w);
        DrawRectangle(w / 2 - bar_w / 2, prompt_y + 22, bar_w, 10, COL_PANEL);
        DrawRectangle(w / 2 - bar_w / 2, prompt_y + 22, filled, 10, COL_GOLD);
        DrawRectangleLines(w / 2 - bar_w / 2, prompt_y + 22, bar_w, 10, COL_BORDER);
    } else if (snap->phase == APP_DICE_PHASE_ROLLING) {
        draw_ui_text(lang, "데구르르... 굴러가는 중!", "ROLLING...",
                     w / 2, prompt_y, 18, false, COL_CYAN);
        /* Step slowdown pip dots showing remaining tumbles before landing */
        for (int s = 0; s < APP_DICE_ROLL_STEPS; ++s) {
            int dx = w / 2 - 45 + s * 18;
            bool done = (s <= (int)snap->roll_step);
            DrawRectangle(dx - 4, prompt_y + 24, 8, 8, done ? COL_CYAN : COL_PANEL);
            DrawRectangleLines(dx - 4, prompt_y + 24, 8, 8, COL_CYAN);
        }
    } else if (is_result && !hide_chrome) {
        Color rc = face_accent_color(snap->active_face);
        const char *cap = result_caption(snap->active_face, lang);
        if (lang == APP_DICE_LANG_KO) {
            kr_font_draw_centered(cap, w / 2, 318, false, rc);
        } else {
            draw_ascii_centered(cap, w / 2, 320, 16, rc);
        }

        app_dice_rect_t nb = layout->next_button;
        float ndy = snap->next_pressed ? 3.0f : 0.0f;
        Rectangle nrec = {(float)nb.x, (float)nb.y + ndy, (float)nb.width, (float)nb.height};
        bool last = (snap->current_player + 1U >= snap->player_count);
        Color fill = last ? COL_GOLD : COL_GREEN;
        if (snap->next_pressed) {
            fill = ColorBrightness(fill, -0.20f);
        }
        DrawRectangleRounded(nrec, 0.38f, 8, fill);
        draw_ui_text(lang,
                     last ? "결과 보기" : "다음 플레이어",
                     last ? "SEE WINNER" : "NEXT PLAYER",
                     nb.x + nb.width / 2, (int)nrec.y + (lang == APP_DICE_LANG_KO ? 14 : 16),
                     20, true, COL_BG_TOP);
    }

    if (!hide_chrome) {
        draw_footer(snap, layout, true, w);
    }
}

static void draw_pixel_crown(int cx, int y)
{
    Color g = COL_GOLD;
    DrawRectangle(cx - 18, y + 10, 36, 8, g);
    DrawRectangle(cx - 18, y + 2, 6, 10, g);
    DrawRectangle(cx - 3, y - 2, 6, 14, g);
    DrawRectangle(cx + 12, y + 2, 6, 10, g);
    DrawRectangle(cx - 12, y + 6, 24, 6, g);
    DrawRectangle(cx - 2, y + 12, 4, 4, COL_CORAL);
}

static void draw_summary_screen(const dice_snapshot_t *snap, const app_dice_layout_t *layout,
                                int w)
{
    app_dice_lang_t lang = snap->lang;

    /* Winner Banner */
    Rectangle banner = {62.0f, 18.0f, (float)(w - 124), 94.0f};
    DrawRectangleRounded(banner, 0.28f, 8, COL_PANEL);
    DrawRectangleRoundedLines(banner, 0.28f, 8, COL_GOLD);
    draw_pixel_crown(w / 2, 26);

    char ko_title[48], en_title[48];
    char ko_sub[48], en_sub[48];
    if (snap->player_count == 1U) {
        snprintf(ko_title, sizeof(ko_title), "솔로 결과!");
        snprintf(en_title, sizeof(en_title), "SOLO RESULT!");
        snprintf(ko_sub, sizeof(ko_sub), "최고 점수: %u점", (unsigned)snap->highest_roll);
        snprintf(en_sub, sizeof(en_sub), "YOUR ROLL: %u", (unsigned)snap->highest_roll);
    } else if (snap->winner_count == 1U) {
        int win_idx = 0;
        for (int i = 0; i < (int)snap->player_count; ++i) {
            if ((snap->winner_mask >> i) & 1U) {
                win_idx = i + 1;
                break;
            }
        }
        snprintf(ko_title, sizeof(ko_title), "%d번 승리!", win_idx);
        snprintf(en_title, sizeof(en_title), "PLAYER %d WINS!", win_idx);
        snprintf(ko_sub, sizeof(ko_sub), "최고 점수: %u점", (unsigned)snap->highest_roll);
        snprintf(en_sub, sizeof(en_sub), "TOP ROLL: %u", (unsigned)snap->highest_roll);
    } else {
        snprintf(ko_title, sizeof(ko_title), "공동 우승!");
        snprintf(en_title, sizeof(en_title), "TIE WINNER!");
        char list[32] = {0};
        size_t pos = 0;
        for (int i = 0; i < (int)snap->player_count; ++i) {
            if ((snap->winner_mask >> i) & 1U) {
                int n = snprintf(list + pos, sizeof(list) - pos, "%sP%d", pos ? "," : "", i + 1);
                if (n > 0 && pos + (size_t)n < sizeof(list)) {
                    pos += (size_t)n;
                }
            }
        }
        snprintf(ko_sub, sizeof(ko_sub), "%s (최고 %u점)", list, (unsigned)snap->highest_roll);
        snprintf(en_sub, sizeof(en_sub), "%s (ROLL %u)", list, (unsigned)snap->highest_roll);
    }

    draw_ui_text(lang, ko_title, en_title, w / 2, lang == APP_DICE_LANG_KO ? 50 : 52,
                 24, true, COL_GOLD);
    draw_ui_text(lang, ko_sub, en_sub, w / 2, 84, 15, false, COL_TEXT_MAIN);

    /* All player roll cards (1..8) */
    int count = (int)snap->player_count;
    int cols = (count <= 4) ? count : 4;
    int rows = (count <= 4) ? 1 : 2;
    int area_w = w - 64;
    int gap = 10;
    int card_w = (area_w - gap * (cols - 1)) / cols;
    if (card_w > 110) {
        card_w = 110;
    }
    int card_h = (rows == 1) ? 168 : 104;
    int y0 = (rows == 1) ? 152 : 126;

    for (int i = 0; i < count; ++i) {
        int r = i / 4;
        int c = i % 4;
        int row_cols = (r == 0 && rows == 2) ? 4 : (count - r * 4);
        int row_w = row_cols * card_w + (row_cols - 1) * gap;
        int cx = (w - row_w) / 2 + c * (card_w + gap);
        int cy = y0 + r * (card_h + 12);

        bool win = ((snap->winner_mask >> i) & 1U) != 0U;
        Rectangle card = {(float)cx, (float)cy, (float)card_w, (float)card_h};
        DrawRectangleRounded(card, 0.22f, 6, win ? COL_GOLD_DARK : COL_PANEL_DARK);
        DrawRectangleRoundedLines(card, 0.22f, 6, win ? COL_GOLD : COL_BORDER);
        if (win) {
            Rectangle inner = {card.x + 2.0f, card.y + 2.0f, card.width - 4.0f, card.height - 4.0f};
            DrawRectangleRoundedLines(inner, 0.20f, 6, COL_GOLD);
        }

        char plbl[12];
        snprintf(plbl, sizeof(plbl), "P%d", i + 1);
        draw_ascii_centered(plbl, cx + card_w / 2, cy + 8, 16, win ? COL_GOLD : COL_TEXT_MUTED);

        int die_sz = (rows == 1) ? 58 : 42;
        int die_cy = cy + (rows == 1 ? 76 : 52);
        draw_mini_die_face(cx + card_w / 2, die_cy, die_sz, snap->player_rolls[i], win);

        if (win) {
            draw_ui_text(lang, "우승", "WIN", cx + card_w / 2,
                         cy + (rows == 1 ? 132 : 80), 14, false, COL_GOLD);
        } else {
            char vtxt[8];
            snprintf(vtxt, sizeof(vtxt), "%u", (unsigned)snap->player_rolls[i]);
            draw_ascii_centered(vtxt, cx + card_w / 2, cy + (rows == 1 ? 132 : 80), 16, COL_TEXT_MAIN);
        }
    }

    /* Dual action buttons */
    app_dice_rect_t rb = layout->summary_replay_btn;
    app_dice_rect_t sb = layout->summary_setup_btn;
    Rectangle rrec = {(float)rb.x, (float)rb.y + (snap->replay_pressed ? 3.0f : 0.0f),
                      (float)rb.width, (float)rb.height};
    DrawRectangleRounded(rrec, 0.36f, 8, snap->replay_pressed ? COL_GREEN_DARK : COL_GREEN);
    draw_ui_text(lang, "다시 굴리기", "PLAY AGAIN", rb.x + rb.width / 2,
                 (int)rrec.y + (lang == APP_DICE_LANG_KO ? 15 : 18), 18, true, COL_BG_TOP);

    Rectangle srec = {(float)sb.x, (float)sb.y + (snap->setup_btn_pressed ? 3.0f : 0.0f),
                      (float)sb.width, (float)sb.height};
    DrawRectangleRounded(srec, 0.36f, 8, snap->setup_btn_pressed ? COL_CYAN_DARK : COL_PANEL);
    DrawRectangleRoundedLines(srec, 0.36f, 8, COL_CYAN);
    draw_ui_text(lang, "인원 변경", "PLAYERS", sb.x + sb.width / 2,
                 (int)srec.y + (lang == APP_DICE_LANG_KO ? 15 : 18), 18, true, COL_TEXT_MAIN);

    draw_footer(snap, layout, false, w);
}

static void draw_pause_overlay(app_dice_lang_t lang, int w, int h)
{
    DrawRectangle(0, 0, w, h, Fade(COL_BG_TOP, 0.72f));
    Rectangle card = {(float)(w / 2 - 114), (float)(h / 2 - 48), 228.0f, 96.0f};
    DrawRectangleRounded(card, 0.25f, 8, COL_PANEL);
    DrawRectangleRoundedLines(card, 0.25f, 8, COL_GOLD);
    draw_ui_text(lang, "일시정지", "PAUSED", w / 2,
                 h / 2 - (lang == APP_DICE_LANG_KO ? 28 : 26), 30, true, COL_GOLD);
    draw_ui_text(lang, "P 키로 계속하기", "PRESS P TO RESUME", w / 2,
                 h / 2 + 13, 14, false, COL_TEXT_MUTED);
}

void dice_view_draw_preview_cube(dice_view_state_t *view, int cx, int cy,
                                 float rx, float ry, float rz, float bounce, int scale)
{
    if (view) {
        draw_pixel_cube_3d(view, cx, cy, rx, ry, rz, bounce, scale);
    }
}

void dice_view_render(dice_view_state_t *view, const dice_snapshot_t *snap,
                      const app_dice_layout_t *layout, int width, int height)
{
    DrawRectangleGradientV(0, 0, width, height, COL_BG_TOP, COL_BG_BOTTOM);

    if (snap->phase == APP_DICE_PHASE_SETUP) {
        draw_setup_screen(view, snap, layout, width);
    } else if (snap->phase == APP_DICE_PHASE_SUMMARY) {
        draw_summary_screen(snap, layout, width);
    } else {
        draw_turn_screen(view, snap, layout, width);
    }

    if (snap->paused) {
        draw_pause_overlay(snap->lang, width, height);
    }
}
