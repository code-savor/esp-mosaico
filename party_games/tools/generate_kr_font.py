#!/usr/bin/env python3
"""Generate compact 2-bit anti-aliased Korean/ASCII bitmap font tables for dice_game."""
from __future__ import annotations

from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

FONT_PATH = "/System/Library/Fonts/AppleSDGothicNeo.ttc"
PROJECT_ROOT = Path(__file__).resolve().parents[1]
OUT_C = PROJECT_ROOT / "components/app_game_runtime/kr_font.c"
OUT_H = PROJECT_ROOT / "components/app_game_runtime/private/kr_font.h"

STRINGS_SM = [
    "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz !?.-:/%+,()~·",
    # Home launcher
    "모자이코 파티 플레이할 게임을 선택하세요",
    "카메라 가위바위보 터치 가위바위보 3판 선승 대결 시작하기",
    "AI 손인식 안내면 진거! 운빨게임",
    "콜라병 돌리기 회전하는 콜라병 병을 돌려 걸린 사람!",
    "주사위 배틀 흔들어봐 흔들어 굴리기",
    "홈 한글 초기화",
    # 3D Pixel Cola Bottle Spin
    "병을 터치하거나 밀어 돌리세요!",
    "1234567890시 방향 통과 중...",
    "이 방향의 사람이 걸렸어요!",
    # Camera RPS
    "카메라 (나) 촬영 사진 CPU (3D 픽셀) 3선승 · AI 손인식",
    "카메라 켜는 중... 카메라 대기 중 대기 중 준비...",
    "손을 보여주세요 지금 내세요! 미인식 손 미검출 늦게 냄 (미인식)!",
    "카메라 앞에 손을 준비! 늦지 않게 바로 내세요!",
    "결과 확인 중... 다음 라운드",
    # Rock-Paper-Scissors
    "나 라운드 선승제 연승 최고 준비",
    "바위 보 가위",
    "아래에서 손을 선택하세요",
    "바위가 가위를 이겼어요!",
    "보가 바위를 감쌌어요!",
    "가위가 보를 잘랐어요!",
    "비겼어요! 다시 한 판!",
    "전적 승 패 무승부",
    "가위... 바위... 보!",
    # 3D Pixel Cola Bottle Spin
    "콜라병 돌리기",
    "빙글빙글 도는 중!",
    "당첨! 시 방향!",
    "병 돌리기",
    "더 세게 돌리기!",
    "다시 돌리기",
    # 3D Pixel Dice Battle
    "인원을 선택하세요 1~8명",
    "번 플레이어 차례 우승 공동 최고 점수 결과",
    "모자이코를 흔들어주세요! 흔드는 중... 멈추면 굴러요!",
    "데구르르... 굴러가는 중!",
    "앗, 1점! 다음엔 더 높게!",
    "2점! 조금 아쉽네요",
    "3점! 딱 중간이네요",
    "4점! 꽤 좋은 점수!",
    "5점! 아주 높아요!",
    "6점! 대박 최고점!",
    "인원 선택 인원 변경 다시 굴리기",
    "눌러서 흔들기 다음 플레이어 결과 보기",
    "일시정지 P 키로 계속하기",
    "솔로 플레이 완료!",
]

STRINGS_LG = [
    "0123456789CPU!?. ~명번()·",
    # Home launcher
    "모자이코 파티",
    "카메라 가위바위보",
    "가위바위보",
    "주사위 배틀",
    # Camera RPS
    "게임 시작 (3·2·1)",
    "보!",
    "늦게 냄! 패배",
    "다음 라운드",
    "결과 확인 중...",
    # Rock-Paper-Scissors
    "바위 보 가위",
    "승리! 패배! 무승부!",
    "매치 최종 승리!",
    "CPU 매치 승리",
    "다시 하기",
    "가위... 바위... 보!",
    # 3D Pixel Cola Bottle Spin
    "콜라병 돌리기",
    "빙글빙글 도는 중!",
    "당첨! 시 방향!",
    "병 돌리기",
    "더 세게 돌리기!",
    "다시 돌리기",
    # 3D Pixel Dice Battle
    "게임 시작",
    "번 승리!",
    "공동 우승!",
    "솔로 결과!",
    "다시 굴리기",
    "인원 변경",
    "다음 플레이어",
    "결과 보기",
    "눌러서 흔들기",
    "흔드는 중!",
    "일시정지",
    "명",
]


def unique_chars(strings: list[str]) -> list[str]:
    seen = set()
    for s in strings:
        for ch in s:
            seen.add(ch)
    return sorted(seen, key=ord)


def rasterize_font(size: int, face_index: int, chars: list[str], prefix: str) -> tuple[str, int]:
    font = ImageFont.truetype(FONT_PATH, size, index=face_index)
    ascent, descent = font.getmetrics()
    line_height = ascent + descent

    entries = []
    data_bytes: list[int] = []

    for ch in chars:
        advance = max(1, int(round(font.getlength(ch))))
        bbox = font.getbbox(ch)
        if bbox is None or ch == " ":
            entries.append((ord(ch), 0, 0, 0, 0, advance, 0))
            continue

        x0, y0, x1, y1 = bbox
        gw = max(0, x1 - x0)
        gh = max(0, y1 - y0)
        if gw == 0 or gh == 0:
            entries.append((ord(ch), 0, 0, 0, 0, advance, 0))
            continue

        img = Image.new("L", (gw + 4, gh + 4), 0)
        draw = ImageDraw.Draw(img)
        draw.text((2 - x0, 2 - y0), ch, fill=255, font=font)

        offset = len(data_bytes)
        packed = 0
        shift = 6
        for py in range(gh):
            for px in range(gw):
                v = img.getpixel((px + 2, py + 2))
                q = 0 if v < 42 else (1 if v < 112 else (2 if v < 185 else 3))
                packed |= q << shift
                if shift == 0:
                    data_bytes.append(packed)
                    packed = 0
                    shift = 6
                else:
                    shift -= 2
        if shift != 6:
            data_bytes.append(packed)

        entries.append((ord(ch), gw, gh, x0, y0, advance, offset))

    lines = [f"static const uint8_t {prefix}_bitmap[{len(data_bytes)}] = {{"]
    for i in range(0, len(data_bytes), 16):
        chunk = ", ".join(f"0x{b:02x}" for b in data_bytes[i : i + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append(f"static const kr_glyph_t {prefix}_glyphs[{len(entries)}] = {{")
    for cp, gw, gh, ox, oy, adv, off in entries:
        lines.append(
            f"    {{0x{cp:04X}U, {gw}U, {gh}U, {ox}, {oy}, {adv}U, {off}U}},"
        )
    lines.append("};")
    lines.append(
        f"static const kr_font_t {prefix}_font = "
        f"{{{line_height}U, {len(entries)}U, {prefix}_glyphs, {prefix}_bitmap}};"
    )
    return "\n".join(lines), len(data_bytes)


def main() -> None:
    sm_code, sm_bytes = rasterize_font(15, 4, unique_chars(STRINGS_SM), "s_kr_sm")
    lg_code, lg_bytes = rasterize_font(21, 6, unique_chars(STRINGS_LG), "s_kr_lg")

    OUT_H.write_text(
        """// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include "raylib_lite_raylib.h"

/** Measure UTF-8 Korean/ASCII string width in pixels. */
int kr_font_measure(const char *utf8, bool large);

/** Draw UTF-8 Korean/ASCII string centered horizontally at (cx, y). */
void kr_font_draw_centered(const char *utf8, int cx, int y, bool large, Color color);
""",
        encoding="utf-8",
    )

    OUT_C.write_text(
        f"""// SPDX-License-Identifier: Apache-2.0
/* Auto-generated by tools/generate_kr_font.py from Apple SD Gothic Neo. */
#include <stdint.h>
#include "private/kr_font.h"

typedef struct {{
    uint32_t codepoint;
    uint8_t width;
    uint8_t height;
    int8_t offset_x;
    int8_t offset_y;
    uint8_t advance;
    uint32_t data_offset;
}} kr_glyph_t;

typedef struct {{
    uint8_t line_height;
    uint16_t count;
    const kr_glyph_t *glyphs;
    const uint8_t *bitmap;
}} kr_font_t;

{sm_code}

{lg_code}

static uint32_t next_utf8(const char **ptr)
{{
    const unsigned char *p = (const unsigned char *)*ptr;
    unsigned char c = *p++;
    if (c < 0x80U) {{
        *ptr = (const char *)p;
        return c;
    }}
    if ((c & 0xE0U) == 0xC0U && (p[0] & 0xC0U) == 0x80U) {{
        uint32_t cp = ((uint32_t)(c & 0x1FU) << 6) | (uint32_t)(p[0] & 0x3FU);
        *ptr = (const char *)(p + 1);
        return cp;
    }}
    if ((c & 0xF0U) == 0xE0U && (p[0] & 0xC0U) == 0x80U && (p[1] & 0xC0U) == 0x80U) {{
        uint32_t cp = ((uint32_t)(c & 0x0FU) << 12) |
                      ((uint32_t)(p[0] & 0x3FU) << 6) |
                      (uint32_t)(p[1] & 0x3FU);
        *ptr = (const char *)(p + 2);
        return cp;
    }}
    *ptr = (const char *)p;
    return '?';
}}

static const kr_glyph_t *find_glyph(const kr_font_t *font, uint32_t cp)
{{
    uint32_t lo = 0U;
    uint32_t hi = font->count;
    while (lo < hi) {{
        uint32_t mid = lo + (hi - lo) / 2U;
        uint32_t cur = font->glyphs[mid].codepoint;
        if (cur == cp) {{
            return &font->glyphs[mid];
        }}
        if (cur < cp) {{
            lo = mid + 1U;
        }} else {{
            hi = mid;
        }}
    }}
    return NULL;
}}

int kr_font_measure(const char *utf8, bool large)
{{
    if (!utf8) {{
        return 0;
    }}
    const kr_font_t *font = large ? &s_kr_lg_font : &s_kr_sm_font;
    int width = 0;
    const char *p = utf8;
    while (*p) {{
        uint32_t cp = next_utf8(&p);
        const kr_glyph_t *g = find_glyph(font, cp);
        if (g) {{
            width += (int)g->advance;
        }}
    }}
    return width;
}}

void kr_font_draw_centered(const char *utf8, int cx, int y, bool large, Color color)
{{
    if (!utf8) {{
        return;
    }}
    const kr_font_t *font = large ? &s_kr_lg_font : &s_kr_sm_font;
    int total_w = kr_font_measure(utf8, large);
    int pen_x = cx - total_w / 2;
    const char *p = utf8;
    static const float s_alpha_lut[4] = {{0.0f, 0.34f, 0.68f, 1.0f}};

    while (*p) {{
        uint32_t cp = next_utf8(&p);
        const kr_glyph_t *g = find_glyph(font, cp);
        if (!g) {{
            continue;
        }}
        uint32_t bit_idx = 0U;
        int gx0 = pen_x + (int)g->offset_x;
        int gy0 = y + (int)g->offset_y;
        for (uint8_t row = 0U; row < g->height; ++row) {{
            for (uint8_t col = 0U; col < g->width; ++col) {{
                uint8_t byte = font->bitmap[g->data_offset + (bit_idx >> 2)];
                uint8_t q = (uint8_t)((byte >> (6U - ((bit_idx & 3U) << 1))) & 3U);
                ++bit_idx;
                if (q == 3U) {{
                    DrawPixel(gx0 + (int)col, gy0 + (int)row, color);
                }} else if (q > 0U) {{
                    DrawPixel(gx0 + (int)col, gy0 + (int)row, ColorAlpha(color, s_alpha_lut[q]));
                }}
            }}
        }}
        pen_x += (int)g->advance;
    }}
}}
""",
        encoding="utf-8",
    )
    print(f"Generated kr_font.c ({sm_bytes + lg_bytes} bytes bitmap data)")


if __name__ == "__main__":
    main()
