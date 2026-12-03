// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "../../app_game/include/app_game.h"
#include "bottle_view.h"
#include "cam_rps_view.h"
#include "dice_view.h"

void home_view_render(cam_rps_view_state_t *cam_view, bottle_view_state_t *bottle_view,
                      dice_view_state_t *dice_view, const app_game_snapshot_t *snap,
                      const app_party_home_layout_t *layout, int width, int height);
