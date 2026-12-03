// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "private/bottle_view.h"
#include "private/kr_font.h"
#include "raylib_lite_raylib.h"

#define PI_F 3.14159265358979323846f

/* Shared Mosaico Party arcade pixel-art palette */
static const Color COL_BG_TOP        = {12, 16, 32, 255};
static const Color COL_BG_BOTTOM     = {26, 18, 48, 255};
static const Color COL_PANEL         = {26, 34, 58, 255};
static const Color COL_PANEL_DARK    = {18, 24, 42, 255};
static const Color COL_BORDER        = {62, 78, 120, 255};
static const Color COL_TEXT_MAIN     = {246, 249, 255, 255};
static const Color COL_TEXT_MUTED    = {154, 170, 206, 255};

static const Color COL_CYAN          = {66, 198, 255, 255};
static const Color COL_GOLD          = {255, 210, 74, 255};
static const Color COL_GOLD_DARK     = {118, 86, 20, 255};
static const Color COL_GREEN         = {56, 232, 148, 255};
static const Color COL_GREEN_DARK    = {20, 96, 68, 255};
static const Color COL_RED           = {255, 76, 98, 255};
static const Color COL_RED_DARK      = {126, 24, 42, 255};
static const Color COL_TABLE_INNER   = {20, 27, 48, 255};
static const Color COL_TABLE_RIM     = {34, 44, 74, 255};

/* Palette indices for the 76x76 3D pixel-art glass Cola bottle */
enum {
    BPX_EMPTY = 0,
    BPX_OUTLINE = 1,
    /* Dark caramel cola inside green-tinted glass */
    BPX_COLA_SPEC = 2,
    BPX_COLA_HI = 3,
    BPX_COLA_MID = 4,
    BPX_COLA_DARK = 5,
    /* Iconic red cola label */
    BPX_LABEL_HI = 6,
    BPX_LABEL_MID = 7,
    BPX_LABEL_DARK = 8,
    /* Iconic crisp white ribbon wave on label */
    BPX_STRIPE_HI = 9,
    BPX_STRIPE_SHADE = 10,
    /* Translucent aqua-green glass neck & thick glass base */
    BPX_GLASS_SPEC = 11,
    BPX_GLASS_HI = 12,
    BPX_GLASS_MID = 13,
    BPX_GLASS_DARK = 14,
    /* Fizzy caramel foam meniscus inside neck */
    BPX_FOAM_HI = 15,
    BPX_FOAM_MID = 16,
    /* Crimped red & gold metallic crown bottle cap (pointer end!) */
    BPX_CAP_HI = 17,
    BPX_CAP_MID = 18,
    BPX_CAP_DARK = 19,
    BPX_CAP_GOLD = 20,
};

static const Color s_bottle_palette[21] = {
    [BPX_EMPTY]        = {0, 0, 0, 0},
    [BPX_OUTLINE]      = {18, 22, 40, 255},

    [BPX_COLA_SPEC]    = {210, 246, 240, 255},
    [BPX_COLA_HI]      = {136, 68, 34, 255},
    [BPX_COLA_MID]     = {84, 36, 18, 255},
    [BPX_COLA_DARK]    = {44, 18, 10, 255},

    [BPX_LABEL_HI]     = {255, 72, 86, 255},
    [BPX_LABEL_MID]    = {218, 30, 48, 255},
    [BPX_LABEL_DARK]   = {136, 16, 30, 255},

    [BPX_STRIPE_HI]    = {255, 250, 246, 255},
    [BPX_STRIPE_SHADE] = {216, 206, 206, 255},

    [BPX_GLASS_SPEC]   = {238, 255, 252, 255},
    [BPX_GLASS_HI]     = {166, 224, 212, 255},
    [BPX_GLASS_MID]    = {106, 164, 154, 255},
    [BPX_GLASS_DARK]   = {58, 102, 100, 255},

    [BPX_FOAM_HI]      = {224, 162, 102, 255},
    [BPX_FOAM_MID]     = {166, 104, 54, 255},

    [BPX_CAP_HI]       = {255, 96, 106, 255},
    [BPX_CAP_MID]      = {224, 34, 54, 255},
    [BPX_CAP_DARK]     = {134, 16, 32, 255},
    [BPX_CAP_GOLD]     = {255, 214, 78, 255},
};

typedef struct {
    float x, y, z;
} bv3_t;

static bv3_t bv3_sub(bv3_t a, bv3_t b)
{
    return (bv3_t){a.x - b.x, a.y - b.y, a.z - b.z};
}

static bv3_t bv3_cross(bv3_t a, bv3_t b)
{
    return (bv3_t){
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

static float bv3_dot(bv3_t a, bv3_t b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static uint32_t next_view_rng(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x517CC1B7U;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static float edge_fn(float ax, float ay, float bx, float by, float cx, float cy)
{
    return (cx - ax) * (by - ay) - (cy - ay) * (bx - ax);
}

static void raster_tri_z(bottle_view_state_t *view,
                         float x0, float y0, float z0,
                         float x1, float y1, float z1,
                         float x2, float y2, float z2,
                         uint8_t color_idx)
{
    float area = edge_fn(x0, y0, x1, y1, x2, y2);
    if (fabsf(area) < 0.20f) {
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
    if (max_x > BOTTLE_GRID_SIZE - 2) max_x = BOTTLE_GRID_SIZE - 2;
    if (max_y > BOTTLE_GRID_SIZE - 2) max_y = BOTTLE_GRID_SIZE - 2;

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
                int idx = py * BOTTLE_GRID_SIZE + px;
                if (zi < view->z_buf[idx]) {
                    view->z_buf[idx] = zi;
                    view->pixel_buf[idx] = color_idx;
                }
            }
        }
    }
}

/* Classic contour glass Cola bottle profile along local -Y (cap tip) to +Y (base). */
enum {
    MAT_CAP_TOP = 0,
    MAT_CAP_GOLD,
    MAT_GLASS_NECK,
    MAT_FOAM,
    MAT_COLA,
    MAT_LABEL_RED,
    MAT_LABEL_STRIPE,
    MAT_GLASS_BASE,
};

typedef struct {
    float y;
    float r;
    uint8_t mat;
} profile_ring_t;

static const profile_ring_t s_cola_profile[] = {
    { -1.80f, 0.00f, MAT_CAP_TOP },      /* 0: Cap flat center */
    { -1.78f, 0.24f, MAT_CAP_TOP },      /* 1: Cap top rim */
    { -1.60f, 0.27f, MAT_CAP_GOLD },     /* 2: Crimped gold crown skirt */
    { -1.56f, 0.21f, MAT_GLASS_NECK },   /* 3: Glass lip collar */
    { -1.16f, 0.23f, MAT_GLASS_NECK },   /* 4: Slender clear neck */
    { -1.04f, 0.27f, MAT_FOAM },         /* 5: Cola foam meniscus */
    { -0.46f, 0.54f, MAT_COLA },         /* 6: Curved upper cola shoulder */
    { -0.22f, 0.56f, MAT_LABEL_RED },    /* 7: Upper red cola label band */
    { -0.06f, 0.55f, MAT_LABEL_STRIPE }, /* 8: Crisp white cola ribbon band */
    {  0.18f, 0.52f, MAT_LABEL_RED },    /* 9: Lower red cola label band */
    {  0.42f, 0.45f, MAT_COLA },         /* 10: Iconic contour pinched waist */
    {  0.94f, 0.58f, MAT_COLA },         /* 11: Iconic flared lower hip */
    {  1.46f, 0.52f, MAT_COLA },         /* 12: Lower body taper */
    {  1.66f, 0.44f, MAT_GLASS_BASE },   /* 13: Thick translucent glass heel */
    {  1.74f, 0.00f, MAT_GLASS_BASE },   /* 14: Base center */
};

#define COLA_RING_COUNT ((int)(sizeof(s_cola_profile) / sizeof(s_cola_profile[0])))
#define COLA_SIDES 10

static uint8_t shade_cola_material(uint8_t mat, float ndotl, float spec)
{
    switch (mat) {
    case MAT_CAP_TOP:
        if (ndotl > 0.72f) return BPX_CAP_HI;
        if (ndotl > 0.30f) return BPX_CAP_MID;
        return BPX_CAP_DARK;
    case MAT_CAP_GOLD:
        return (ndotl > 0.22f) ? BPX_CAP_GOLD : BPX_CAP_DARK;
    case MAT_GLASS_NECK:
    case MAT_GLASS_BASE:
        if (spec > 0.86f) return BPX_GLASS_SPEC;
        if (ndotl > 0.62f) return BPX_GLASS_HI;
        if (ndotl > 0.24f) return BPX_GLASS_MID;
        return BPX_GLASS_DARK;
    case MAT_FOAM:
        return (ndotl > 0.42f) ? BPX_FOAM_HI : BPX_FOAM_MID;
    case MAT_LABEL_RED:
        if (ndotl > 0.68f) return BPX_LABEL_HI;
        if (ndotl > 0.28f) return BPX_LABEL_MID;
        return BPX_LABEL_DARK;
    case MAT_LABEL_STRIPE:
        return (ndotl > 0.36f) ? BPX_STRIPE_HI : BPX_STRIPE_SHADE;
    case MAT_COLA:
    default:
        if (spec > 0.88f) return BPX_COLA_SPEC;
        if (ndotl > 0.62f) return BPX_COLA_HI;
        if (ndotl > 0.24f) return BPX_COLA_MID;
        return BPX_COLA_DARK;
    }
}

void bottle_view_draw_cola_3d(bottle_view_state_t *view, int cx, int cy,
                              float angle_rad, float roll_rad, int pixel_scale)
{
    if (!view || pixel_scale < 1) {
        return;
    }

    const int N = BOTTLE_GRID_SIZE;
    memset(view->pixel_buf, 0, sizeof(view->pixel_buf));
    for (int i = 0; i < N * N; ++i) {
        view->z_buf[i] = 32000;
    }

    /* Precompute ring vertices in world space:
     * 1) Bottle sits along local Y (-Y = cap, +Y = base) with gentle lengthwise roll.
     * 2) Rotate by angle_rad around Z so angle_rad=0 points straight UP (12 o'clock)
     *    and +PI/2 points RIGHT (3 o'clock).
     * 3) Apply slight 3D tabletop perspective tilt (pitch around X) so the bottle
     *    shows true 3D volume, cylindrical shading, and crimped cap depth! */
    const float cos_a = cosf(angle_rad);
    const float sin_a = sinf(angle_rad);
    const float pitch = 0.26f; /* subtle elevated tabletop 3D view */
    const float cos_p = cosf(pitch);
    const float sin_p = sinf(pitch);
    const float cam_dist = 8.4f;
    const float focal = 148.0f;
    const float half_g = (float)N * 0.5f;

    /* Key light from top-left-front for crisp arcade 3D specular highlight */
    const bv3_t light_dir = {-0.38f, -0.52f, 0.76f};

    float cos_phi[COLA_SIDES];
    float sin_phi[COLA_SIDES];
    float flute_mul[COLA_SIDES];
    for (int si = 0; si < COLA_SIDES; ++si) {
        float phi = roll_rad + ((float)si * (2.0f * PI_F / (float)COLA_SIDES));
        cos_phi[si] = cosf(phi);
        sin_phi[si] = sinf(phi);
        flute_mul[si] = 1.0f + 0.04f * cosf((float)si * PI_F);
    }

    bv3_t wv[COLA_RING_COUNT][COLA_SIDES];
    float px[COLA_RING_COUNT][COLA_SIDES];
    float py[COLA_RING_COUNT][COLA_SIDES];
    float pz[COLA_RING_COUNT][COLA_SIDES];

    for (int ri = 0; ri < COLA_RING_COUNT; ++ri) {
        float ly = s_cola_profile[ri].y;
        float lr = s_cola_profile[ri].r;
        /* Subtle 5-lobe contour ripple on lower glass hip */
        bool fluted = (ri == 10 || ri == 11);
        for (int si = 0; si < COLA_SIDES; ++si) {
            float r = fluted ? (lr * flute_mul[si]) : lr;
            float lx = r * cos_phi[si];
            float lz = r * sin_phi[si];

            /* Rotate around tabletop Z axis (0 = cap pointing -Y / 12 o'clock) */
            float rx = lx * cos_a - ly * sin_a;
            float ry = lx * sin_a + ly * cos_a;
            float rz = lz;

            /* Tilt toward elevated camera (pitch around X) */
            float ty = ry * cos_p - rz * sin_p;
            float tz = ry * sin_p + rz * cos_p;

            wv[ri][si] = (bv3_t){rx, ty, tz};
            float depth = cam_dist - tz;
            if (depth < 1.0f) depth = 1.0f;
            float inv = focal / depth;
            px[ri][si] = half_g + rx * inv;
            py[ri][si] = half_g + ty * inv;
            pz[ri][si] = depth;
        }
    }

    for (int ri = 0; ri < COLA_RING_COUNT - 1; ++ri) {
        uint8_t mat = s_cola_profile[ri + 1].mat;
        if (ri == 0) mat = MAT_CAP_TOP;
        for (int si = 0; si < COLA_SIDES; ++si) {
            int sn = (si + 1) % COLA_SIDES;

            bv3_t a = wv[ri][si];
            bv3_t b = wv[ri][sn];
            bv3_t c = wv[ri + 1][sn];
            bv3_t d = wv[ri + 1][si];

            /* Compute outward normal (e2 x e1 points outward from cylinder axis) */
            bv3_t e1 = (s_cola_profile[ri].r > 0.001f) ? bv3_sub(b, a) : bv3_sub(c, a);
            bv3_t e2 = bv3_sub(d, a);
            bv3_t n = bv3_cross(e2, e1);
            float nlen = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
            if (nlen < 1e-5f) {
                continue;
            }
            n.x /= nlen;
            n.y /= nlen;
            n.z /= nlen;
            /* Backface cull faces pointing away from camera (+Z) */
            if (n.z <= -0.05f) {
                continue;
            }

            float ndotl = bv3_dot(n, light_dir);
            if (ndotl < 0.0f) ndotl = 0.0f;
            /* Blinn-Phong half-vector specular for glossy glass bottle highlight */
            float hx = light_dir.x * 0.56f;
            float hy = light_dir.y * 0.56f;
            float hz = (light_dir.z + 1.0f) * 0.56f;
            float spec = n.x * hx + n.y * hy + n.z * hz;
            if (spec < 0.0f) spec = 0.0f;

            uint8_t col_idx = shade_cola_material(mat, ndotl, spec);

            if (s_cola_profile[ri].r > 0.001f) {
                raster_tri_z(view,
                             px[ri][si], py[ri][si], pz[ri][si],
                             px[ri][sn], py[ri][sn], pz[ri][sn],
                             px[ri + 1][sn], py[ri + 1][sn], pz[ri + 1][sn],
                             col_idx);
            }
            if (s_cola_profile[ri + 1].r > 0.001f) {
                raster_tri_z(view,
                             px[ri][si], py[ri][si], pz[ri][si],
                             px[ri + 1][sn], py[ri + 1][sn], pz[ri + 1][sn],
                             px[ri + 1][si], py[ri + 1][si], pz[ri + 1][si],
                             col_idx);
            }
        }
    }

    /* 1-pixel crisp arcade outline pass (matches 3D pixel hand & dice) */
    for (int y = 1; y < N - 1; ++y) {
        for (int x = 1; x < N - 1; ++x) {
            int idx = y * N + x;
            if (view->pixel_buf[idx] != BPX_EMPTY) {
                continue;
            }
            uint8_t u = view->pixel_buf[idx - N];
            uint8_t d = view->pixel_buf[idx + N];
            uint8_t l = view->pixel_buf[idx - 1];
            uint8_t r = view->pixel_buf[idx + 1];
            if ((u > BPX_OUTLINE) || (d > BPX_OUTLINE) ||
                (l > BPX_OUTLINE) || (r > BPX_OUTLINE)) {
                view->pixel_buf[idx] = BPX_OUTLINE;
            }
        }
    }

    /* Blit horizontal runs for fast DMA/primitive batching */
    int ox = cx - (N * pixel_scale) / 2;
    int oy = cy - (N * pixel_scale) / 2;
    for (int y = 0; y < N; ++y) {
        int x = 0;
        const uint8_t *row = &view->pixel_buf[y * N];
        while (x < N) {
            uint8_t c = row[x];
            if (c == BPX_EMPTY) {
                ++x;
                continue;
            }
            int run = 1;
            while (x + run < N && row[x + run] == c) {
                ++run;
            }
            DrawRectangle(ox + x * pixel_scale, oy + y * pixel_scale,
                          run * pixel_scale, pixel_scale, s_bottle_palette[c]);
            x += run;
        }
    }
}

static void spawn_cap_sparks(bottle_view_state_t *view, float sx, float sy, int count, float speed_boost)
{
    int spawned = 0;
    for (int i = 0; i < BOTTLE_MAX_SPARKS && spawned < count; ++i) {
        if (view->sparks[i].life > 0.0f) {
            continue;
        }
        float a = ((float)(next_view_rng(&view->rng) & 0xFFU) / 255.0f) * (2.0f * PI_F);
        float sp = (1.6f + ((float)(next_view_rng(&view->rng) & 0x7FU) / 127.0f) * 3.8f) * speed_boost;
        view->sparks[i].x = sx;
        view->sparks[i].y = sy;
        view->sparks[i].vx = cosf(a) * sp;
        view->sparks[i].vy = sinf(a) * sp;
        view->sparks[i].max_life = 14.0f + (float)(next_view_rng(&view->rng) % 14U);
        view->sparks[i].life = view->sparks[i].max_life;
        view->sparks[i].color_kind = (uint8_t)(next_view_rng(&view->rng) % 4U);
        view->sparks[i].size = (uint8_t)(3U + (next_view_rng(&view->rng) % 3U));
        ++spawned;
    }
}

void bottle_view_reset(bottle_view_state_t *view)
{
    if (!view) {
        return;
    }
    memset(view, 0, sizeof(*view));
    view->rng = 0x3C6EF372U;
}

void bottle_view_step(bottle_view_state_t *view, const bottle_snapshot_t *snap,
                      const app_bottle_layout_t *layout)
{
    if (!view || !snap || !layout) {
        return;
    }

    float cap_dist = (float)layout->table_radius * 0.70f;
    float cap_x = (float)layout->table_cx + sinf(snap->angle_rad) * cap_dist;
    float cap_y = (float)layout->table_cy - cosf(snap->angle_rad) * cap_dist;

    if (snap->phase == APP_BOTTLE_PHASE_SPINNING && snap->speed_norm > 0.22f && (snap->tick & 1U) == 0U) {
        spawn_cap_sparks(view, cap_x, cap_y, 1, 0.7f + snap->speed_norm * 0.6f);
    }

    if (snap->result_seq != view->last_result_seq) {
        view->last_result_seq = snap->result_seq;
        if (snap->phase == APP_BOTTLE_PHASE_RESULT) {
            view->flash_alpha = 0.85f;
            spawn_cap_sparks(view, cap_x, cap_y, 18, 1.35f);
        }
    }

    if (view->flash_alpha > 0.0f) {
        view->flash_alpha *= 0.86f;
        if (view->flash_alpha < 0.02f) {
            view->flash_alpha = 0.0f;
        }
    }

    for (int i = 0; i < BOTTLE_MAX_SPARKS; ++i) {
        if (view->sparks[i].life > 0.0f) {
            view->sparks[i].x += view->sparks[i].vx;
            view->sparks[i].y += view->sparks[i].vy;
            view->sparks[i].vx *= 0.92f;
            view->sparks[i].vy *= 0.92f;
            view->sparks[i].life -= 1.0f;
        }
    }
}

static void draw_ascii_centered(const char *text, int cx, int y, int font_size, Color color)
{
    int tw = MeasureText(text, font_size);
    DrawText(text, cx - tw / 2, y, font_size, color);
}

static void draw_ui_text(app_bottle_lang_t lang, const char *ko_text, const char *en_text,
                         int cx, int y, int en_size, bool ko_large, Color color)
{
    if (lang == APP_BOTTLE_LANG_KO) {
        kr_font_draw_centered(ko_text, cx, y, ko_large, color);
    } else {
        draw_ascii_centered(en_text, cx, y, en_size, color);
    }
}

static void draw_footer_pill(app_bottle_rect_t r, bool pressed, Color border_col,
                             app_bottle_lang_t lang, const char *ko_lbl, const char *en_lbl)
{
    Rectangle box = {(float)r.x, (float)r.y + (pressed ? 1.0f : 0.0f), (float)r.width, (float)r.height};
    DrawRectangleRounded(box, 0.48f, 6, pressed ? COL_PANEL : COL_PANEL_DARK);
    DrawRectangleRoundedLines(box, 0.48f, 6, pressed ? COL_GOLD : border_col);
    draw_ui_text(lang, ko_lbl, en_lbl, r.x + r.width / 2,
                 (int)box.y + (lang == APP_BOTTLE_LANG_KO ? 5 : 7), 13, false, COL_TEXT_MAIN);
}

void bottle_view_render(bottle_view_state_t *view, const bottle_snapshot_t *snap,
                        const app_bottle_layout_t *layout, int width, int height)
{
    app_bottle_lang_t lang = snap->lang;

    /* 1) Arcade deep indigo background + twinkling stars */
    DrawRectangleGradientV(0, 0, width, height, COL_BG_TOP, COL_BG_BOTTOM);
    for (int i = 0; i < 14; ++i) {
        int sx = ((i * 101 + 37) % (width - 80)) + 40;
        int sy = ((i * 73 + 23) % (height - 80)) + 40;
        float tw = 0.22f + 0.18f * sinf((float)snap->tick * 0.08f + (float)i * 1.3f);
        DrawRectangle(sx, sy, 3, 3, Fade((i & 1) ? COL_RED : COL_CYAN, tw));
    }

    /* 2) Top status header (R60 corner-safe) */
    {
        Rectangle hdr = {66.0f, 14.0f, (float)(width - 132), 62.0f};
        bool is_res = (snap->phase == APP_BOTTLE_PHASE_RESULT);
        Color hdr_border = is_res ? COL_GOLD
                                  : ((snap->phase == APP_BOTTLE_PHASE_SPINNING) ? COL_RED : COL_CYAN);
        DrawRectangleRounded(hdr, 0.34f, 8, is_res ? COL_RED_DARK : COL_PANEL);
        DrawRectangleRoundedLines(hdr, 0.34f, 8, hdr_border);

        if (snap->phase == APP_BOTTLE_PHASE_IDLE) {
            draw_ui_text(lang, "콜라병 돌리기", "SPIN THE BOTTLE", width / 2,
                         lang == APP_BOTTLE_LANG_KO ? 20 : 22, 20, true, COL_GOLD);
            draw_ui_text(lang, "병을 터치하거나 밀어 돌리세요!", "FLICK OR TAP THE BOTTLE!", width / 2,
                         52, 12, false, COL_TEXT_MUTED);
        } else if (snap->phase == APP_BOTTLE_PHASE_SPINNING) {
            draw_ui_text(lang, "빙글빙글 도는 중!", "SPINNING...", width / 2,
                         lang == APP_BOTTLE_LANG_KO ? 20 : 22, 22, true, COL_RED);
            char ko_sub[36], en_sub[36];
            snprintf(ko_sub, sizeof(ko_sub), "%u시 방향 통과 중...", (unsigned)snap->clock_hour);
            snprintf(en_sub, sizeof(en_sub), "PASSING %u O'CLOCK...", (unsigned)snap->clock_hour);
            draw_ui_text(lang, ko_sub, en_sub, width / 2, 52, 12, false, COL_TEXT_MAIN);
        } else {
            char ko_hit[40], en_hit[40];
            snprintf(ko_hit, sizeof(ko_hit), "당첨! %u시 방향!", (unsigned)snap->clock_hour);
            snprintf(en_hit, sizeof(en_hit), "PICKED! %u O'CLOCK!", (unsigned)snap->clock_hour);
            draw_ui_text(lang, ko_hit, en_hit, width / 2,
                         lang == APP_BOTTLE_LANG_KO ? 20 : 22, 20, true, COL_GOLD);
            draw_ui_text(lang, "이 방향의 사람이 걸렸어요!", "THIS DIRECTION IS CHOSEN!", width / 2,
                         52, 12, false, COL_TEXT_MAIN);
        }
    }

    /* 3) Circular Party Tabletop Arena with 12 clock-direction markers */
    {
        int cx = layout->table_cx;
        int cy = layout->table_cy;
        int R = layout->table_radius;

        /* Outer glow + rim */
        if (snap->phase == APP_BOTTLE_PHASE_RESULT) {
            float pulse = 0.20f + 0.14f * sinf((float)snap->tick * 0.24f);
            DrawCircle(cx, cy, (float)(R + 9), Fade(COL_GOLD, pulse));
        }
        DrawCircle(cx, cy, (float)(R + 3), COL_TABLE_RIM);
        DrawCircle(cx, cy, (float)R, COL_TABLE_INNER);
        DrawCircleLines(cx, cy, (float)R,
                        snap->phase == APP_BOTTLE_PHASE_RESULT ? COL_GOLD : COL_BORDER);
        DrawCircleLines(cx, cy, (float)(R - 24), Fade(COL_BORDER, 0.45f));
        DrawCircleLines(cx, cy, (float)(R - 62), Fade(COL_CYAN, 0.22f));

        /* Spotlight cone beaming out from the bottle cap direction */
        float dir_x = sinf(snap->angle_rad);
        float dir_y = -cosf(snap->angle_rad);
        if (snap->phase == APP_BOTTLE_PHASE_RESULT || snap->phase == APP_BOTTLE_PHASE_SPINNING) {
            float cone_half = (snap->phase == APP_BOTTLE_PHASE_RESULT) ? 0.24f : 0.16f;
            float cone_alpha = (snap->phase == APP_BOTTLE_PHASE_RESULT)
                                   ? (0.28f + 0.12f * sinf((float)snap->tick * 0.22f))
                                   : 0.14f;
            float a1 = snap->angle_rad - cone_half;
            float a2 = snap->angle_rad + cone_half;
            Vector2 p0 = {(float)cx, (float)cy};
            Vector2 p1 = {(float)cx + sinf(a1) * (float)(R - 4),
                          (float)cy - cosf(a1) * (float)(R - 4)};
            Vector2 p2 = {(float)cx + sinf(a2) * (float)(R - 4),
                          (float)cy - cosf(a2) * (float)(R - 4)};
            Color beam_col = (snap->phase == APP_BOTTLE_PHASE_RESULT) ? COL_GOLD : COL_RED;
            DrawTriangle(p0, p2, p1, Fade(beam_col, cone_alpha));
            DrawTriangle(p0, p1, p2, Fade(beam_col, cone_alpha));
        }

        /* 12 clock direction markers around the tabletop rim */
        for (int h = 1; h <= 12; ++h) {
            float a = (float)(h % 12) * (PI_F / 6.0f);
            float sx = sinf(a);
            float sy = -cosf(a);
            bool active = (snap->clock_hour == (uint8_t)h) && (snap->phase != APP_BOTTLE_PHASE_IDLE);
            bool major = ((h % 3) == 0);

            int dot_r = R - 13;
            int dx = cx + (int)(sx * (float)dot_r);
            int dy = cy + (int)(sy * (float)dot_r);

            if (active && snap->phase == APP_BOTTLE_PHASE_RESULT) {
                DrawCircle(dx, dy, 13.0f, COL_GOLD);
                DrawCircleLines(dx, dy, 15.0f, COL_RED);
                char num[4];
                snprintf(num, sizeof(num), "%d", h);
                draw_ascii_centered(num, dx, dy - 6, 12, COL_BG_TOP);
            } else if (active) {
                DrawCircle(dx, dy, 11.0f, COL_RED);
                char num[4];
                snprintf(num, sizeof(num), "%d", h);
                draw_ascii_centered(num, dx, dy - 6, 12, COL_TEXT_MAIN);
            } else if (major) {
                DrawCircle(dx, dy, 10.0f, COL_PANEL);
                DrawCircleLines(dx, dy, 10.0f, COL_CYAN);
                char num[4];
                snprintf(num, sizeof(num), "%d", h);
                draw_ascii_centered(num, dx, dy - 5, 11, COL_CYAN);
            } else {
                DrawCircle(dx, dy, 4.0f, COL_BORDER);
            }
        }

        /* Rotating pointer arrow right outside the tabletop rim pointing at the chosen person! */
        if (snap->phase == APP_BOTTLE_PHASE_RESULT) {
            float pulse_r = (float)(R + 10) + 4.0f * sinf((float)snap->tick * 0.28f);
            float perp_x = -dir_y;
            float perp_y = dir_x;
            Vector2 tip = {(float)cx + dir_x * (pulse_r + 14.0f),
                           (float)cy + dir_y * (pulse_r + 14.0f)};
            Vector2 bl  = {(float)cx + dir_x * pulse_r + perp_x * 9.0f,
                           (float)cy + dir_y * pulse_r + perp_y * 9.0f};
            Vector2 br  = {(float)cx + dir_x * pulse_r - perp_x * 9.0f,
                           (float)cy + dir_y * pulse_r - perp_y * 9.0f};
            DrawTriangle(tip, bl, br, COL_GOLD);
            DrawTriangle(tip, br, bl, COL_GOLD);
        }

        /* Ground drop shadow directly beneath the 3D Cola bottle (s >= 2 is narrow neck/cap) */
        for (int s = -3; s <= 3; ++s) {
            float t = (float)s * 22.0f;
            float sh_r = (s >= 2) ? 14.0f : 23.0f;
            DrawCircle(cx + (int)(dir_x * t) + 6, cy + (int)(dir_y * t) + 10,
                       sh_r, Fade(BLACK, 0.24f));
        }

        /* True 3D Pixel-Art Glass Cola Bottle! */
        bottle_view_draw_cola_3d(view, cx, cy, snap->angle_rad, snap->roll_rad, 3);

        /* Fizzy cola sparks */
        for (int i = 0; i < BOTTLE_MAX_SPARKS; ++i) {
            if (view->sparks[i].life <= 0.0f) {
                continue;
            }
            float a = view->sparks[i].life / view->sparks[i].max_life;
            Color sc = COL_GOLD;
            if (view->sparks[i].color_kind == 1U) sc = COL_RED;
            else if (view->sparks[i].color_kind == 2U) sc = COL_CYAN;
            else if (view->sparks[i].color_kind == 3U) sc = COL_TEXT_MAIN;
            int sz = (int)view->sparks[i].size;
            DrawRectangle((int)view->sparks[i].x - sz / 2, (int)view->sparks[i].y - sz / 2,
                          sz, sz, Fade(sc, a));
        }

        /* Subtle ring flash on stop */
        if (view->flash_alpha > 0.02f) {
            DrawCircleLines(cx, cy, (float)(R - 2), Fade(COL_GOLD, view->flash_alpha));
            DrawCircleLines(cx, cy, (float)(R - 4), Fade(COL_TEXT_MAIN, view->flash_alpha * 0.7f));
        }
    }

    /* 4) Big tactile Spin / Spin Again CTA button */
    {
        app_bottle_rect_t br = layout->spin_button;
        float dy = snap->spin_pressed ? 3.0f : 0.0f;
        Rectangle shadow = {(float)br.x, (float)br.y + 4.0f, (float)br.width, (float)br.height};
        DrawRectangleRounded(shadow, 0.36f, 8, Fade(BLACK, 0.35f));

        Color fill = COL_RED;
        Color txt = COL_TEXT_MAIN;
        const char *ko_cta = "병 돌리기";
        const char *en_cta = "SPIN BOTTLE";
        if (snap->phase == APP_BOTTLE_PHASE_SPINNING) {
            fill = snap->spin_pressed ? COL_GOLD_DARK : COL_PANEL;
            txt = COL_GOLD;
            ko_cta = "더 세게 돌리기!";
            en_cta = "SPIN FASTER!";
        } else if (snap->phase == APP_BOTTLE_PHASE_RESULT) {
            fill = snap->spin_pressed ? COL_GREEN_DARK : COL_GREEN;
            txt = snap->spin_pressed ? COL_TEXT_MAIN : COL_BG_TOP;
            ko_cta = "다시 돌리기";
            en_cta = "SPIN AGAIN";
        } else if (snap->spin_pressed) {
            fill = COL_RED_DARK;
        }

        Rectangle btn = {(float)br.x, (float)br.y + dy, (float)br.width, (float)br.height};
        DrawRectangleRounded(btn, 0.36f, 8, fill);
        DrawRectangleRoundedLines(btn, 0.36f, 8,
                                  snap->phase == APP_BOTTLE_PHASE_SPINNING ? COL_GOLD : Fade(COL_TEXT_MAIN, 0.35f));
        draw_ui_text(lang, ko_cta, en_cta, br.x + br.width / 2,
                     (int)btn.y + (lang == APP_BOTTLE_LANG_KO ? 10 : 13), 18, true, txt);
    }

    /* 5) Centered 2-pill footer: HOME | RESET (language toggle is Home-only) */
    draw_footer_pill(layout->home_button, snap->home_pressed, COL_BORDER, lang, "홈", "HOME");
    draw_footer_pill(layout->reset_button, snap->reset_pressed, COL_BORDER, lang, "초기화", "RESET");

    if (snap->paused) {
        DrawRectangle(0, 0, width, height, Fade(COL_BG_TOP, 0.72f));
        Rectangle card = {(float)(width / 2 - 114), (float)(height / 2 - 48), 228.0f, 96.0f};
        DrawRectangleRounded(card, 0.25f, 8, COL_PANEL);
        DrawRectangleRoundedLines(card, 0.25f, 8, COL_GOLD);
        draw_ui_text(lang, "일시정지", "PAUSED", width / 2,
                     height / 2 - (lang == APP_BOTTLE_LANG_KO ? 28 : 26), 30, true, COL_GOLD);
        draw_ui_text(lang, "P 키로 계속하기", "PRESS P TO RESUME", width / 2,
                     height / 2 + 13, 14, false, COL_TEXT_MUTED);
    }
}
