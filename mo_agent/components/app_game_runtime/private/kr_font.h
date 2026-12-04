// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "raylib_lite_raylib.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Measure width of a single-line UTF-8 string in pixels at integer scale (1 or 2). */
int kr_measure_text(const char *utf8, int scale);

/** Draw single-line UTF-8 string at (x, y). */
void kr_draw_text(const char *utf8, int x, int y, int scale, Color color);

/** Draw single-line UTF-8 string horizontally centered at center_x. */
void kr_draw_text_centered(const char *utf8, int center_x, int y, int scale, Color color);

/** Measure total pixel height of wrapped UTF-8 text inside max_width. */
int kr_measure_wrapped_height(const char *utf8, int max_width, int scale, int line_gap);

/**
 * Draw wrapped UTF-8 text inside clip rectangle (x, y, max_width, max_height),
 * shifted upward by scroll_y pixels. Returns total content height in pixels.
 */
int kr_draw_wrapped_text(const char *utf8, int x, int y, int max_width, int max_height,
                         int scroll_y, int scale, int line_gap, Color color);

#ifdef __cplusplus
}
#endif
