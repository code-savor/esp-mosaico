// SPDX-License-Identifier: Apache-2.0
#include <math.h>
#include <stdio.h>
#include "private/bottle_view.h"
#include "private/cam_rps_view.h"
#include "private/dice_view.h"
#include "private/home_view.h"
#include "private/kr_font.h"
#include "private/rps_view.h"
#include "raylib_lite_raylib.h"

static const Color COL_BG_TOP     = {12, 16, 32, 255};
static const Color COL_BG_BOTTOM  = {24, 18, 46, 255};
static const Color COL_PANEL      = {26, 34, 58, 255};
static const Color COL_PANEL_DARK = {18, 24, 42, 255};
static const Color COL_BORDER     = {60, 76, 118, 255};
static const Color COL_TEXT_MAIN  = {246, 249, 255, 255};
static const Color COL_TEXT_MUTED = {154, 170, 206, 255};

static const Color COL_CYAN       = {66, 198, 255, 255};
static const Color COL_CYAN_DARK  = {22, 68, 108, 255};
static const Color COL_GOLD       = {255, 210, 74, 255};
static const Color COL_GOLD_DARK  = {118, 86, 20, 255};
static const Color COL_GREEN      = {56, 232, 148, 255};
static const Color COL_GREEN_DARK = {20, 96, 68, 255};
static const Color COL_RED        = {255, 92, 112, 255};
static const Color COL_RED_DARK   = {118, 26, 44, 255};
static const Color COL_ORANGE     = {255, 168, 56, 255};

static void draw_ascii_centered(const char *text, int cx, int y, int font_size, Color color)
{
    int tw = MeasureText(text, font_size);
    DrawText(text, cx - tw / 2, y, font_size, color);
}

static void draw_ui_text(app_party_lang_t lang, const char *ko_text, const char *en_text,
                         int cx, int y, int en_size, bool ko_large, Color color)
{
    if (lang == APP_PARTY_LANG_KO) {
        kr_font_draw_centered(ko_text, cx, y, ko_large, color);
    } else {
        draw_ascii_centered(en_text, cx, y, en_size, color);
    }
}

static void draw_card_frame(app_party_rect_t r, bool pressed, bool focused, Color accent, Color accent_dark)
{
    float dy = pressed ? 3.0f : 0.0f;
    Rectangle shadow = {(float)r.x, (float)r.y + 5.0f, (float)r.width, (float)r.height};
    DrawRectangleRounded(shadow, 0.14f, 8, Fade(BLACK, 0.35f));

    Rectangle box = {(float)r.x, (float)r.y + dy, (float)r.width, (float)r.height};
    DrawRectangleRounded(box, 0.14f, 8, pressed ? accent_dark : COL_PANEL);
    DrawRectangleRoundedLines(box, 0.14f, 8, focused ? accent : COL_BORDER);
    if (focused) {
        Rectangle inner = {box.x + 2.0f, box.y + 2.0f, box.width - 4.0f, box.height - 4.0f};
        DrawRectangleRoundedLines(inner, 0.13f, 8, Fade(accent, 0.7f));
    }

    DrawRectangle((int)box.x + 9, (int)box.y + 9, 4, 4, Fade(accent, 0.7f));
    DrawRectangle((int)(box.x + box.width) - 13, (int)box.y + 9, 4, 4, Fade(accent, 0.7f));
}

void home_view_render(cam_rps_view_state_t *cam_view, bottle_view_state_t *bottle_view,
                      dice_view_state_t *dice_view, const app_game_snapshot_t *snap,
                      const app_party_home_layout_t *layout, int width, int height)
{
    app_party_lang_t lang = snap->lang;

    DrawRectangleGradientV(0, 0, width, height, COL_BG_TOP, COL_BG_BOTTOM);

    for (int i = 0; i < 16; ++i) {
        int sx = ((i * 97 + 43) % (width - 80)) + 40;
        int sy = ((i * 71 + 29) % (height - 80)) + 40;
        float twinkle = 0.25f + 0.20f * sinf((float)snap->tick * 0.08f + (float)i * 1.1f);
        DrawRectangle(sx, sy, 3, 3, Fade(COL_CYAN, twinkle));
    }

    /* Compact Header badge (R60 corner safe) */
    Rectangle header = {66.0f, 14.0f, (float)(width - 132), 60.0f};
    DrawRectangleRounded(header, 0.34f, 8, COL_PANEL);
    DrawRectangleRoundedLines(header, 0.34f, 8, COL_CYAN);
    draw_ui_text(lang, "모자이코 파티", "MOSAICO PARTY", width / 2,
                 lang == APP_PARTY_LANG_KO ? 19 : 22, 22, true, COL_GOLD);
    draw_ui_text(lang, "플레이할 게임을 선택하세요", "CHOOSE A GAME", width / 2,
                 50, 12, false, COL_TEXT_MUTED);

    /* Top-Left Card (focus=0): Camera AI RPS with live 3D pixel hand */
    {
        app_party_rect_t r = layout->cam_rps_card;
        float dy = snap->home_cam_rps_pressed ? 3.0f : 0.0f;
        int cx = r.x + r.width / 2;
        draw_card_frame(r, snap->home_cam_rps_pressed, snap->home_focus == 0U, COL_GREEN, COL_GREEN_DARK);

        Rectangle tag = {(float)(cx - 54), (float)r.y + 9.0f + dy, 108.0f, 20.0f};
        DrawRectangleRounded(tag, 0.45f, 6, COL_GREEN_DARK);
        draw_ui_text(lang, "AI 손인식", "AI VISION", cx,
                     (int)tag.y + (lang == APP_PARTY_LANG_KO ? 2 : 4), 11, false, COL_GREEN);

        int hand_cy = r.y + 68 + (int)dy;
        DrawCircle(cx, hand_cy, 30.0f, Fade(COL_GREEN, 0.14f));
        DrawCircleLines(cx, hand_cy, 30.0f, Fade(COL_GREEN, 0.55f));
        app_rps_choice_t demo_pose = (app_rps_choice_t)(APP_RPS_ROCK + ((snap->tick / 48U) % 3U));
        float demo_yaw = 0.42f * sinf((float)snap->tick * 0.07f);
        float demo_pitch = 0.16f * sinf((float)snap->tick * 0.11f);
        cam_rps_view_draw_hand_3d(cam_view, cx, hand_cy, demo_pose, 1.0f,
                                  demo_pitch, demo_yaw, 0.0f, 1);

        draw_ui_text(lang, "카메라 가위바위보", "CAMERA RPS", cx,
                     r.y + (lang == APP_PARTY_LANG_KO ? 108 : 110) + (int)dy, 16, false, COL_TEXT_MAIN);
        draw_ui_text(lang, "안내면 진거!", "SHOW OR LOSE!", cx,
                     r.y + 134 + (int)dy, 11, false, COL_TEXT_MUTED);
    }

    /* Top-Right Card (focus=1): 3D Pixel Cola Bottle Spin */
    {
        app_party_rect_t r = layout->bottle_card;
        float dy = snap->home_bottle_pressed ? 3.0f : 0.0f;
        int cx = r.x + r.width / 2;
        draw_card_frame(r, snap->home_bottle_pressed, snap->home_focus == 1U, COL_RED, COL_RED_DARK);

        Rectangle tag = {(float)(cx - 64), (float)r.y + 9.0f + dy, 128.0f, 20.0f};
        DrawRectangleRounded(tag, 0.45f, 6, COL_RED_DARK);
        draw_ui_text(lang, "회전하는 콜라병", "SPINNING COLA", cx,
                     (int)tag.y + (lang == APP_PARTY_LANG_KO ? 2 : 4), 10, false, COL_RED);

        int bottle_cy = r.y + 68 + (int)dy;
        DrawCircle(cx, bottle_cy, 30.0f, Fade(COL_RED, 0.14f));
        DrawCircleLines(cx, bottle_cy, 30.0f, Fade(COL_RED, 0.55f));
        float preview_angle = (float)snap->tick * 0.045f;
        float preview_roll = (float)snap->tick * 0.032f;
        bottle_view_draw_cola_3d(bottle_view, cx, bottle_cy, preview_angle, preview_roll, 1);

        draw_ui_text(lang, "콜라병 돌리기", "SPIN BOTTLE", cx,
                     r.y + (lang == APP_PARTY_LANG_KO ? 108 : 110) + (int)dy, 16, false, COL_TEXT_MAIN);
        draw_ui_text(lang, "병을 돌려 걸린 사람!", "SPIN TO PICK!", cx,
                     r.y + 134 + (int)dy, 11, false, COL_TEXT_MUTED);
    }

    /* Bottom-Left Card (focus=2): Touch Rock-Paper-Scissors */
    {
        app_party_rect_t r = layout->rps_card;
        float dy = snap->home_rps_pressed ? 3.0f : 0.0f;
        int cx = r.x + r.width / 2;
        draw_card_frame(r, snap->home_rps_pressed, snap->home_focus == 2U, COL_CYAN, COL_CYAN_DARK);

        Rectangle tag = {(float)(cx - 52), (float)r.y + 9.0f + dy, 104.0f, 20.0f};
        DrawRectangleRounded(tag, 0.45f, 6, COL_CYAN_DARK);
        draw_ui_text(lang, "운빨게임", "LUCK GAME", cx,
                     (int)tag.y + (lang == APP_PARTY_LANG_KO ? 2 : 4), 11, false, COL_CYAN);

        int icon_cy = r.y + 68 + (int)dy;
        int bob = (int)(sinf((float)snap->tick * 0.10f) * 3.0f);
        app_rps_choice_t showcase = (app_rps_choice_t)(APP_RPS_ROCK + ((snap->tick / 45U) % 3U));
        Color halo_col = (showcase == APP_RPS_ROCK) ? COL_CYAN
                         : ((showcase == APP_RPS_PAPER) ? COL_GREEN : COL_ORANGE);
        DrawCircle(cx, icon_cy, 30.0f, Fade(halo_col, 0.16f));
        DrawCircleLines(cx, icon_cy, 30.0f, Fade(halo_col, 0.55f));
        rps_view_draw_hand_icon(showcase, cx, icon_cy + bob, 0.76f);

        draw_ui_text(lang, "터치 가위바위보", "TOUCH RPS", cx,
                     r.y + (lang == APP_PARTY_LANG_KO ? 108 : 110) + (int)dy, 16, false, COL_TEXT_MAIN);
        draw_ui_text(lang, "3판 선승 대결", "FIRST TO 3", cx,
                     r.y + 134 + (int)dy, 11, false, COL_TEXT_MUTED);
    }

    /* Bottom-Right Card (focus=3): 3D Pixel Dice Battle */
    {
        app_party_rect_t r = layout->dice_card;
        float dy = snap->home_dice_pressed ? 3.0f : 0.0f;
        int cx = r.x + r.width / 2;
        draw_card_frame(r, snap->home_dice_pressed, snap->home_focus == 3U, COL_GOLD, COL_GOLD_DARK);

        Rectangle tag = {(float)(cx - 52), (float)r.y + 9.0f + dy, 104.0f, 20.0f};
        DrawRectangleRounded(tag, 0.45f, 6, COL_GOLD_DARK);
        draw_ui_text(lang, "흔들어봐", "SHAKE IT!", cx,
                     (int)tag.y + (lang == APP_PARTY_LANG_KO ? 2 : 4), 11, false, COL_GOLD);

        int die_cy = r.y + 68 + (int)dy;
        DrawCircle(cx, die_cy, 30.0f, Fade(COL_GOLD, 0.14f));
        DrawCircleLines(cx, die_cy, 30.0f, Fade(COL_GOLD, 0.50f));
        dice_view_draw_preview_cube(dice_view, cx, die_cy,
                                    snap->home_rot_x, snap->home_rot_y, snap->home_rot_z,
                                    snap->home_bounce, 1);

        draw_ui_text(lang, "주사위 배틀", "DICE BATTLE", cx,
                     r.y + (lang == APP_PARTY_LANG_KO ? 108 : 110) + (int)dy, 16, false, COL_TEXT_MAIN);
        draw_ui_text(lang, "흔들어 굴리기", "SHAKE TO ROLL", cx,
                     r.y + 134 + (int)dy, 11, false, COL_TEXT_MUTED);
    }

    /* Bottom centered KO | EN segmented pill */
    app_party_rect_t lr = layout->lang_button;
    Rectangle lbox = {(float)lr.x, (float)lr.y, (float)lr.width, (float)lr.height};
    DrawRectangleRounded(lbox, 0.48f, 6, snap->home_lang_pressed ? COL_PANEL : COL_PANEL_DARK);
    DrawRectangleRoundedLines(lbox, 0.48f, 6, COL_CYAN);

    float half_w = (float)(lr.width / 2) - 3.0f;
    Rectangle active_seg = {
        (float)lr.x + (lang == APP_PARTY_LANG_KO ? 3.0f : (float)(lr.width / 2)),
        (float)lr.y + 3.0f,
        half_w,
        (float)lr.height - 6.0f
    };
    DrawRectangleRounded(active_seg, 0.45f, 6, COL_CYAN);

    int left_cx = lr.x + lr.width / 4 + 1;
    int right_cx = lr.x + (lr.width * 3) / 4 - 1;
    kr_font_draw_centered("한글", left_cx, lr.y + 5, false,
                          lang == APP_PARTY_LANG_KO ? COL_BG_TOP : COL_TEXT_MUTED);
    draw_ascii_centered("EN", right_cx, lr.y + 7, 14,
                        lang == APP_PARTY_LANG_EN ? COL_BG_TOP : COL_TEXT_MUTED);

    if (snap->paused) {
        DrawRectangle(0, 0, width, height, Fade(COL_BG_TOP, 0.72f));
        Rectangle card = {(float)(width / 2 - 114), (float)(height / 2 - 48), 228.0f, 96.0f};
        DrawRectangleRounded(card, 0.25f, 8, COL_PANEL);
        DrawRectangleRoundedLines(card, 0.25f, 8, COL_GOLD);
        draw_ui_text(lang, "일시정지", "PAUSED", width / 2,
                     height / 2 - (lang == APP_PARTY_LANG_KO ? 28 : 26), 30, true, COL_GOLD);
        draw_ui_text(lang, "P 키로 계속하기", "PRESS P TO RESUME", width / 2,
                     height / 2 + 13, 14, false, COL_TEXT_MUTED);
    }
}
