// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*agent_portal_saved_cb_t)(void *ctx);

bool agent_portal_start(agent_portal_saved_cb_t on_saved, void *ctx);
void agent_portal_stop(void);
bool agent_portal_is_active(void);
void agent_portal_get_pin(char out[5]);

/* Returns true once if the user updated Wi-Fi settings via the portal. */
bool agent_portal_consume_wifi_reload(void);

/* Call periodically from runtime loop. Returns true if portal auto-closed after 3-min idle timeout. */
bool agent_portal_tick(void);

#ifdef __cplusplus
}
#endif
