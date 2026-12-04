// SPDX-License-Identifier: Apache-2.0
#include "private/kr_font.h"
#include <stdbool.h>

extern const uint8_t g_mo_ascii_8x16[95][16];
extern const size_t g_mo_kr_glyph_count;
extern const uint16_t g_mo_kr_codepoints[];
extern const uint16_t g_mo_kr_bitmaps[][16];

static uint32_t next_utf8_cp(const char **p)
{
    const uint8_t *s = (const uint8_t *)(*p);
    if (!s || *s == 0U) {
        return 0U;
    }
    uint8_t c0 = s[0];
    if (c0 < 0x80U) {
        *p += 1;
        return c0;
    }
    if ((c0 & 0xE0U) == 0xC0U && s[1]) {
        uint32_t cp = ((uint32_t)(c0 & 0x1FU) << 6) | (uint32_t)(s[1] & 0x3FU);
        *p += 2;
        return cp;
    }
    if ((c0 & 0xF0U) == 0xE0U && s[1] && s[2]) {
        uint32_t cp = ((uint32_t)(c0 & 0x0FU) << 12) |
                      ((uint32_t)(s[1] & 0x3FU) << 6) |
                      (uint32_t)(s[2] & 0x3FU);
        *p += 3;
        return cp;
    }
    if ((c0 & 0xF8U) == 0xF0U && s[1] && s[2] && s[3]) {
        uint32_t cp = ((uint32_t)(c0 & 0x07U) << 18) |
                      ((uint32_t)(s[1] & 0x3FU) << 12) |
                      ((uint32_t)(s[2] & 0x3FU) << 6) |
                      (uint32_t)(s[3] & 0x3FU);
        *p += 4;
        return cp;
    }
    *p += 1;
    return '?';
}

static int find_kr_glyph(uint32_t cp)
{
    if (cp > 0xFFFFU || g_mo_kr_glyph_count == 0U) {
        return -1;
    }
    uint16_t target = (uint16_t)cp;
    size_t lo = 0U;
    size_t hi = g_mo_kr_glyph_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2U;
        uint16_t v = g_mo_kr_codepoints[mid];
        if (v == target) {
            return (int)mid;
        }
        if (v < target) {
            lo = mid + 1U;
        } else {
            hi = mid;
        }
    }
    return -1;
}

static bool is_skip_cp(uint32_t cp)
{
    return (cp > 0xFFFFU) ||
           (cp >= 0xFE00U && cp <= 0xFE0FU) ||
           (cp >= 0x200BU && cp <= 0x200FU) ||
           (cp == 0x200DU);
}

static int glyph_advance(uint32_t cp, int scale)
{
    if (is_skip_cp(cp)) {
        return 0;
    }
    if (cp >= 0x20U && cp <= 0x7EU) {
        return 8 * scale;
    }
    if (cp == '\t') {
        return 16 * scale;
    }
    if (find_kr_glyph(cp) >= 0) {
        return 16 * scale;
    }
    return 8 * scale;
}

static void draw_glyph_clipped(uint32_t cp, int x, int y, int scale, Color color,
                               int clip_top, int clip_bot)
{
    if (is_skip_cp(cp) || y + 16 * scale <= clip_top || y >= clip_bot) {
        return;
    }
    if (cp >= 0x20U && cp <= 0x7EU) {
        const uint8_t *rows = g_mo_ascii_8x16[cp - 0x20U];
        for (int r = 0; r < 16; ++r) {
            int py = y + r * scale;
            if (py + scale <= clip_top || py >= clip_bot) continue;
            uint8_t bits = rows[r];
            if (!bits) continue;
            int c = 0;
            while (c < 8) {
                if (bits & (0x80U >> c)) {
                    int start = c;
                    while (c < 8 && (bits & (0x80U >> c))) {
                        ++c;
                    }
                    DrawRectangle(x + start * scale, py, (c - start) * scale, scale, color);
                } else {
                    ++c;
                }
            }
        }
        return;
    }

    int idx = find_kr_glyph(cp);
    if (idx >= 0) {
        const uint16_t *rows = g_mo_kr_bitmaps[idx];
        for (int r = 0; r < 16; ++r) {
            int py = y + r * scale;
            if (py + scale <= clip_top || py >= clip_bot) continue;
            uint16_t bits = rows[r];
            if (!bits) continue;
            int c = 0;
            while (c < 16) {
                if (bits & (0x8000U >> c)) {
                    int start = c;
                    while (c < 16 && (bits & (0x8000U >> c))) {
                        ++c;
                    }
                    DrawRectangle(x + start * scale, py, (c - start) * scale, scale, color);
                } else {
                    ++c;
                }
            }
        }
    } else if (cp > 0x7EU) {
        /* Fallback subtle dot for rare unsupported emoji/CJK characters */
        int py = y + 6 * scale;
        if (py >= clip_top && py + 4 * scale <= clip_bot) {
            DrawRectangle(x + 2 * scale, py, 4 * scale, 4 * scale, Fade(color, 0.55f));
        }
    }
}

int kr_measure_text(const char *utf8, int scale)
{
    if (!utf8 || scale <= 0) {
        return 0;
    }
    int w = 0;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = next_utf8_cp(&p);
        if (cp == 0U || cp == '\n') break;
        w += glyph_advance(cp, scale);
    }
    return w;
}

void kr_draw_text(const char *utf8, int x, int y, int scale, Color color)
{
    if (!utf8 || scale <= 0) {
        return;
    }
    int cx = x;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = next_utf8_cp(&p);
        if (cp == 0U || cp == '\n') break;
        draw_glyph_clipped(cp, cx, y, scale, color, -10000, 10000);
        cx += glyph_advance(cp, scale);
    }
}

void kr_draw_text_centered(const char *utf8, int center_x, int y, int scale, Color color)
{
    int w = kr_measure_text(utf8, scale);
    kr_draw_text(utf8, center_x - w / 2, y, scale, color);
}

static int layout_wrapped(const char *utf8, int x, int y, int max_width, int max_height,
                          int scroll_y, int scale, int line_gap, Color color, bool do_draw)
{
    if (!utf8 || scale <= 0 || max_width <= 0) {
        return 0;
    }
    int line_h = 16 * scale + line_gap;
    int cx = 0;
    int cy = 0;
    int clip_top = y;
    int clip_bot = y + max_height;

    const char *p = utf8;
    while (*p) {
        uint32_t cp = next_utf8_cp(&p);
        if (cp == 0U) break;
        if (cp == '\r') continue;
        if (cp == '\n') {
            cx = 0;
            cy += line_h;
            continue;
        }
        int adv = glyph_advance(cp, scale);
        if (cx > 0 && cx + adv > max_width) {
            cx = 0;
            cy += line_h;
            if (cp == ' ') {
                continue; /* Skip leading space after wrap */
            }
        }
        if (do_draw) {
            draw_glyph_clipped(cp, x + cx, y + cy - scroll_y, scale, color, clip_top, clip_bot);
        }
        cx += adv;
    }
    return cy + 16 * scale;
}

int kr_measure_wrapped_height(const char *utf8, int max_width, int scale, int line_gap)
{
    return layout_wrapped(utf8, 0, 0, max_width, 100000, 0, scale, line_gap, WHITE, false);
}

int kr_draw_wrapped_text(const char *utf8, int x, int y, int max_width, int max_height,
                         int scroll_y, int scale, int line_gap, Color color)
{
    return layout_wrapped(utf8, x, y, max_width, max_height, scroll_y, scale, line_gap, color, true);
}
