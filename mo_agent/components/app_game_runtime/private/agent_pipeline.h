// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include "../../app_game/include/app_game.h"

#ifdef __cplusplus
extern "C" {
#endif

bool agent_pipeline_init(void);
void agent_pipeline_shutdown(void);

/* Non-blocking commands called from the 30 Hz UI/runtime thread */
void agent_pipeline_start_record(void);
void agent_pipeline_stop_record(void);
void agent_pipeline_cancel(void);
void agent_pipeline_new_chat(void);

/* Drain completed events & live mic/TTS amplitude back into app_game on the UI thread */
void agent_pipeline_poll(app_game_handle_t game);

#ifdef __cplusplus
}
#endif
