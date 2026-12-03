// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include "raylib_lite_raylib.h"

/** Measure UTF-8 Korean/ASCII string width in pixels. */
int kr_font_measure(const char *utf8, bool large);

/** Draw UTF-8 Korean/ASCII string centered horizontally at (cx, y). */
void kr_font_draw_centered(const char *utf8, int cx, int y, bool large, Color color);
