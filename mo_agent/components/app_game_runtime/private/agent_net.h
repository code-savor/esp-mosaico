// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool sta_connected;
    bool ap_active;
    char ssid[40];
    char ip_str[20];
    char setup_url[64];
} agent_net_status_t;

bool agent_net_start(void);
void agent_net_stop(void);
void agent_net_ensure_portal_reachable(void);
void agent_net_stop_softap(void);
void agent_net_reload_wifi(void);
void agent_net_select_profile(int index);
void agent_net_select_ssid(const char *ssid);
bool agent_net_consume_profiles_changed(void);
void agent_net_get_status(agent_net_status_t *out);

/* Ensure STA Wi-Fi is connected when communication is needed.
 * Wakes the Wi-Fi manager immediately (retries current AP 3x then scans & switches to backup AP). */
bool agent_net_ensure_connected(uint32_t timeout_ms, const volatile bool *cancel_flag);

/* Report an L3/HTTP transport failure (e.g., AP connected at L2 but internet unreachable).
 * Triggers immediate failover to an alternate saved Wi-Fi profile if available. */
void agent_net_report_comm_failure(void);

/* Scan nearby 2.4 GHz Wi-Fi SSIDs (unique, strongest first). Returns count found. */
int agent_net_scan_ssids(char ssids[][40], int max_count);

#ifdef __cplusplus
}
#endif
