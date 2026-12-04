// SPDX-License-Identifier: Apache-2.0
#include "private/agent_net.h"
#include "private/agent_store.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "mdns.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include "nvs_flash.h"

#define TAG "mo_net"
#define SYSMETA_PART            "sysmeta"
#define SYSMETA_NS              "shared"
#define MAX_WIFI_CAND           3
#define MAX_RETRY_SAME_AP       3
#define CONNECT_ATTEMPT_MS      6500U
#define RETRY_BACKOFF_MS        700U
#define IDLE_RESCAN_MS          4000U

/* EventGroup bits for non-blocking Wi-Fi supervisor */
#define EV_GOT_IP               BIT0
#define EV_DISCONNECTED         BIT1
#define EV_RELOAD               BIT2
#define EV_WAKE_NEEDED          BIT3
#define EV_FORCE_FAILOVER       BIT4
#define EV_STOP                 BIT5
#define EV_SELECT_PROFILE       BIT6

typedef struct {
    char ssid[AGENT_WIFI_SSID_MAX];
    char pass[AGENT_WIFI_PASS_MAX];
} wifi_cand_t;

static SemaphoreHandle_t s_lock = NULL;
static SemaphoreHandle_t s_wifi_op_lock = NULL;
static EventGroupHandle_t s_ev = NULL;
static TaskHandle_t volatile s_mgr_task = NULL;

static agent_net_status_t s_status;
static esp_netif_t *s_sta_netif = NULL;
static esp_netif_t *s_ap_netif = NULL;
static volatile bool s_started = false;
static bool s_mdns_started = false;
static volatile bool s_manual_scan = false;
static volatile bool s_profiles_changed = false;
static volatile uint8_t s_last_disc_reason = 0;
static int64_t s_start_us = 0;

static wifi_cand_t s_cands[MAX_WIFI_CAND];
static int s_cand_count = 0;
static int s_cand_idx = 0;
static volatile int s_select_req_idx = 0;

static void copy_z(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0U) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1U;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* Read Vibe Mode's shared Wi-Fi credentials from sysmeta (strictly NVS_READONLY, never erase!). */
static bool load_shared_wifi(char *ssid, size_t ssid_cap, char *pass, size_t pass_cap)
{
    mbedtls_platform_zeroize(ssid, ssid_cap);
    mbedtls_platform_zeroize(pass, pass_cap);

    esp_err_t err = nvs_flash_init_partition(SYSMETA_PART);
    if (err != ESP_OK && err != ESP_ERR_NVS_NO_FREE_PAGES) {
        ESP_LOGW(TAG, "sysmeta init skipped (%s)", esp_err_to_name(err));
    }

    nvs_handle_t h = 0;
    err = nvs_open_from_partition(SYSMETA_PART, SYSMETA_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return false;
    }

    size_t slen = ssid_cap;
    size_t plen = pass_cap;
    esp_err_t e1 = nvs_get_str(h, "wifi_ssid", ssid, &slen);
    esp_err_t e2 = nvs_get_str(h, "wifi_password", pass, &plen);
    nvs_close(h);

    if (e1 != ESP_OK || !ssid[0]) {
        mbedtls_platform_zeroize(ssid, ssid_cap);
        mbedtls_platform_zeroize(pass, pass_cap);
        return false;
    }
    if (e2 != ESP_OK) pass[0] = '\0';
    return true;
}

static void add_candidate_locked(const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0] || s_cand_count >= MAX_WIFI_CAND) return;
    for (int i = 0; i < s_cand_count; ++i) {
        if (strcmp(s_cands[i].ssid, ssid) == 0) return; /* deduplicate */
    }
    copy_z(s_cands[s_cand_count].ssid, sizeof(s_cands[s_cand_count].ssid), ssid);
    copy_z(s_cands[s_cand_count].pass, sizeof(s_cands[s_cand_count].pass), pass ? pass : "");
    ++s_cand_count;
}

static void build_wifi_candidates(void)
{
    /* Heap-allocate cfg to keep mo_wifi_mgr task stack usage tiny (<1 KB) */
    agent_persisted_cfg_t *cfg = calloc(1, sizeof(*cfg));
    if (!cfg) return;
    agent_store_get(cfg);

    char shared_ssid[AGENT_WIFI_SSID_MAX];
    char shared_pass[AGENT_WIFI_PASS_MAX];
    bool has_shared = load_shared_wifi(shared_ssid, sizeof(shared_ssid),
                                       shared_pass, sizeof(shared_pass));

    /* Atomically seed Wi-Fi 1 from sysmeta/shared if empty (zero RMW race!) */
    if (!cfg->wifi_ssid[0] && has_shared && strcmp(shared_ssid, cfg->wifi2_ssid) != 0) {
        if (agent_store_seed_primary_wifi_if_empty(shared_ssid, shared_pass)) {
            copy_z(cfg->wifi_ssid, sizeof(cfg->wifi_ssid), shared_ssid);
            copy_z(cfg->wifi_pass, sizeof(cfg->wifi_pass), shared_pass);
            s_profiles_changed = true;
            ESP_LOGI(TAG, "Promoted device shared Wi-Fi '%s' into Wi-Fi 1 (primary)", cfg->wifi_ssid);
        }
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    mbedtls_platform_zeroize(s_cands, sizeof(s_cands));
    s_cand_count = 0;
    s_cand_idx = 0;
    add_candidate_locked(cfg->wifi_ssid, cfg->wifi_pass);
    add_candidate_locked(cfg->wifi2_ssid, cfg->wifi2_pass);
    if (has_shared) {
        add_candidate_locked(shared_ssid, shared_pass);
    }
    int n = s_cand_count;
    char log_ssids[MAX_WIFI_CAND][AGENT_WIFI_SSID_MAX];
    for (int i = 0; i < n; ++i) {
        copy_z(log_ssids[i], sizeof(log_ssids[i]), s_cands[i].ssid);
    }
    xSemaphoreGive(s_lock);

    mbedtls_platform_zeroize(cfg, sizeof(*cfg));
    free(cfg);
    mbedtls_platform_zeroize(shared_pass, sizeof(shared_pass));

    ESP_LOGI(TAG, "Loaded %d Wi-Fi profile(s):", n);
    for (int i = 0; i < n; ++i) {
        ESP_LOGI(TAG, "  Wi-Fi #%d: '%s'", i + 1, log_ssids[i]);
    }
}

static bool apply_candidate_and_connect(int idx, int attempt_num)
{
    wifi_cand_t c;
    int total = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    total = s_cand_count;
    if (total <= 0) {
        xSemaphoreGive(s_lock);
        return false;
    }
    idx = idx % total;
    s_cand_idx = idx;
    c = s_cands[idx];
    if (!s_status.ap_active || s_status.sta_connected) {
        copy_z(s_status.ssid, sizeof(s_status.ssid), c.ssid);
    }
    xSemaphoreGive(s_lock);

    wifi_config_t sta_cfg = {0};
    copy_z((char *)sta_cfg.sta.ssid, sizeof(sta_cfg.sta.ssid), c.ssid);
    copy_z((char *)sta_cfg.sta.password, sizeof(sta_cfg.sta.password), c.pass);
    /* Broad router + mobile hotspot compatibility (WPA/WPA2/WPA3-SAE H2E) */
    sta_cfg.sta.threshold.authmode = c.pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    sta_cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    sta_cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    sta_cfg.sta.pmf_cfg.capable = true;
    sta_cfg.sta.pmf_cfg.required = false;
#ifdef WPA3_SAE_PWE_BOTH
    sta_cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
#endif

    xSemaphoreTake(s_wifi_op_lock, portMAX_DELAY);
    esp_err_t e1 = esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);
    mbedtls_platform_zeroize(&sta_cfg, sizeof(sta_cfg));
    mbedtls_platform_zeroize(&c.pass, sizeof(c.pass));

    xEventGroupClearBits(s_ev, EV_GOT_IP | EV_DISCONNECTED);
    esp_err_t e2 = esp_wifi_connect();
    xSemaphoreGive(s_wifi_op_lock);

    ESP_LOGI(TAG, "Connecting Wi-Fi [%d/%d] '%s' (try %d/%d, cfg=%s conn=%s)",
             idx + 1, total, c.ssid, attempt_num, MAX_RETRY_SAME_AP,
             esp_err_to_name(e1), esp_err_to_name(e2));
    return (e2 == ESP_OK);
}

/* Scan nearby 2.4 GHz APs and select the strongest visible saved profile.
 * If avoid_idx >= 0, strongly prefers another visible saved profile over avoid_idx.
 * Returns candidate index (0..s_cand_count-1) or -1 if none visible in scan. */
static int scan_pick_best_candidate(int avoid_idx)
{
    wifi_cand_t local[MAX_WIFI_CAND];
    int n = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    n = s_cand_count;
    for (int i = 0; i < n; ++i) {
        copy_z(local[i].ssid, sizeof(local[i].ssid), s_cands[i].ssid);
        local[i].pass[0] = '\0';
    }
    xSemaphoreGive(s_lock);
    if (n <= 0) return -1;

    xSemaphoreTake(s_wifi_op_lock, portMAX_DELAY);
    (void)esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(60));

    wifi_scan_config_t scan_cfg = {
        .show_hidden = false,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time.active.min = 50,
        .scan_time.active.max = 120,
    };
    esp_err_t err = esp_wifi_scan_start(&scan_cfg, true);
    int best_alt_idx = -1;
    int best_alt_rssi = INT_MIN;
    int best_any_idx = -1;
    int best_any_rssi = INT_MIN;

    if (err == ESP_OK) {
        uint16_t ap_num = 0;
        esp_wifi_scan_get_ap_num(&ap_num);
        if (ap_num > 24) ap_num = 24;
        if (ap_num > 0) {
            wifi_ap_record_t *recs = calloc(ap_num, sizeof(wifi_ap_record_t));
            if (recs) {
                if (esp_wifi_scan_get_ap_records(&ap_num, recs) == ESP_OK) {
                    for (uint16_t r = 0; r < ap_num; ++r) {
                        const char *ap_ssid = (const char *)recs[r].ssid;
                        if (!ap_ssid[0]) continue;
                        for (int i = 0; i < n; ++i) {
                            if (strcmp(local[i].ssid, ap_ssid) == 0) {
                                int rssi = (int)recs[r].rssi;
                                if (rssi > best_any_rssi) {
                                    best_any_rssi = rssi;
                                    best_any_idx = i;
                                }
                                if (i != avoid_idx && rssi > best_alt_rssi) {
                                    best_alt_rssi = rssi;
                                    best_alt_idx = i;
                                }
                            }
                        }
                    }
                }
                free(recs);
            }
        }
    } else {
        ESP_LOGW(TAG, "Roaming scan skipped (%s)", esp_err_to_name(err));
    }
    xSemaphoreGive(s_wifi_op_lock);

    if (best_alt_idx >= 0) {
        ESP_LOGI(TAG, "Smart roam scan picked alternate Wi-Fi #%d '%s' (RSSI %d dBm)",
                 best_alt_idx + 1, local[best_alt_idx].ssid, best_alt_rssi);
        return best_alt_idx;
    }
    if (best_any_idx >= 0) {
        ESP_LOGI(TAG, "Smart roam scan sees Wi-Fi #%d '%s' (RSSI %d dBm)",
                 best_any_idx + 1, local[best_any_idx].ssid, best_any_rssi);
        return best_any_idx;
    }
    ESP_LOGI(TAG, "Smart roam scan: no saved Wi-Fi SSID currently visible");
    return -1;
}

static void start_mdns_once(void)
{
    if (s_mdns_started) return;
    if (mdns_init() == ESP_OK) {
        mdns_hostname_set("mo-agent");
        mdns_instance_name_set("ESP-Mosaico Mo Agent");
        mdns_service_add("Mo Agent Setup", "_http", "_tcp", 80, NULL, 0);
        s_mdns_started = true;
        ESP_LOGI(TAG, "mDNS ready: http://mo-agent.local/setup");
    }
}

static void start_softap_fallback(void)
{
    if (!s_started) return;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool already_ap = s_status.ap_active;
    xSemaphoreGive(s_lock);
    if (already_ap) return;

    if (!s_ap_netif) {
        s_ap_netif = esp_netif_create_default_wifi_ap();
    }
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    char ap_ssid[32];
    snprintf(ap_ssid, sizeof(ap_ssid), "Mosaico-Agent-%02X%02X", mac[4], mac[5]);

    wifi_config_t ap_cfg = {0};
    copy_z((char *)ap_cfg.ap.ssid, sizeof(ap_cfg.ap.ssid), ap_ssid);
    ap_cfg.ap.ssid_len = (uint8_t)strlen(ap_ssid);
    ap_cfg.ap.channel = 6;
    ap_cfg.ap.max_connection = 2;
    ap_cfg.ap.authmode = WIFI_AUTH_OPEN;

    xSemaphoreTake(s_wifi_op_lock, portMAX_DELAY);
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    xSemaphoreGive(s_wifi_op_lock);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_status.ap_active = true;
    if (!s_status.sta_connected) {
        copy_z(s_status.ssid, sizeof(s_status.ssid), ap_ssid);
        copy_z(s_status.ip_str, sizeof(s_status.ip_str), "192.168.4.1");
        copy_z(s_status.setup_url, sizeof(s_status.setup_url), "http://192.168.4.1/setup");
    }
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "SoftAP fallback active: SSID=%s URL=http://192.168.4.1/setup", ap_ssid);
}

void agent_net_stop_softap(void)
{
    if (!s_started) return;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool was_ap = s_status.ap_active;
    s_status.ap_active = false;
    xSemaphoreGive(s_lock);

    /* Always turn off Open SoftAP when the setup portal closes (never leave open AP running!) */
    if (was_ap) {
        xSemaphoreTake(s_wifi_op_lock, portMAX_DELAY);
        esp_wifi_set_mode(WIFI_MODE_STA);
        xSemaphoreGive(s_wifi_op_lock);
        ESP_LOGI(TAG, "SoftAP closed; returned to pure STA mode for clean roaming");
        if (s_ev) xEventGroupSetBits(s_ev, EV_WAKE_NEEDED);
    }
}

/* Lightweight event handler: updates status & signals supervisor task (never blocks/hammers). */
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *ev = (const wifi_event_sta_disconnected_t *)data;
        s_last_disc_reason = ev ? ev->reason : 0;

        xSemaphoreTake(s_lock, portMAX_DELAY);
        bool was_conn = s_status.sta_connected;
        s_status.sta_connected = false;
        xSemaphoreGive(s_lock);

        if (was_conn) {
            ESP_LOGW(TAG, "Wi-Fi disconnected (reason=%u)", (unsigned)s_last_disc_reason);
        }
        /* Always clear EV_GOT_IP so agent_net_ensure_connected() can never busy-loop */
        if (s_ev) {
            xEventGroupClearBits(s_ev, EV_GOT_IP);
            if (!s_manual_scan) {
                xEventGroupSetBits(s_ev, EV_DISCONNECTED);
            }
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ev = (const ip_event_got_ip_t *)data;
        char ip_buf[20];
        snprintf(ip_buf, sizeof(ip_buf), IPSTR, IP2STR(&ev->ip_info.ip));

        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_status.sta_connected = true;
        if (s_cand_count > 0) {
            copy_z(s_status.ssid, sizeof(s_status.ssid), s_cands[s_cand_idx % s_cand_count].ssid);
        }
        copy_z(s_status.ip_str, sizeof(s_status.ip_str), ip_buf);
        snprintf(s_status.setup_url, sizeof(s_status.setup_url), "http://%s/setup", ip_buf);
        char active_ssid[40];
        copy_z(active_ssid, sizeof(active_ssid), s_status.ssid);
        xSemaphoreGive(s_lock);

        ESP_LOGI(TAG, "Wi-Fi STA connected: SSID='%s' IP=%s", active_ssid, ip_buf);
        start_mdns_once();
        if (s_ev) {
            xEventGroupClearBits(s_ev, EV_DISCONNECTED | EV_FORCE_FAILOVER);
            xEventGroupSetBits(s_ev, EV_GOT_IP);
        }
    }
}

/* Dedicated Wi-Fi Supervisor Task:
 * - Retries current Wi-Fi 3 times on disconnect
 * - Runs active 2.4 GHz scan to switch immediately to any visible secondary Wi-Fi (highest RSSI)
 * - Keeps polling in background if all APs are temporarily out of range (never stops permanently!)
 * - Supports instant wake-up & L3 failover when voice communication needs a working connection */
static void wifi_mgr_task(void *arg)
{
    (void)arg;
    int cur_idx = 0;
    int same_ap_retries = 0;
    bool tried_blind_alt = false;

    ESP_LOGI(TAG, "Wi-Fi smart roaming supervisor started");

    while (s_started) {
        EventBits_t pend = xEventGroupGetBits(s_ev);
        if (pend & EV_STOP) break;

        if (pend & EV_RELOAD) {
            xEventGroupClearBits(s_ev, EV_RELOAD | EV_FORCE_FAILOVER | EV_GOT_IP | EV_DISCONNECTED | EV_WAKE_NEEDED);
            build_wifi_candidates();
            cur_idx = 0;
            same_ap_retries = 0;
            tried_blind_alt = false;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_status.sta_connected = false;
            bool ap_on = s_status.ap_active;
            int cand_after = s_cand_count;
            xSemaphoreGive(s_lock);
            xSemaphoreTake(s_wifi_op_lock, portMAX_DELAY);
            (void)esp_wifi_disconnect();
            if (!ap_on && cand_after > 0) {
                (void)esp_wifi_set_mode(WIFI_MODE_STA);
            }
            xSemaphoreGive(s_wifi_op_lock);
            vTaskDelay(pdMS_TO_TICKS(100));
        }

        if (pend & EV_SELECT_PROFILE) {
            xEventGroupClearBits(s_ev, EV_SELECT_PROFILE | EV_FORCE_FAILOVER | EV_GOT_IP | EV_DISCONNECTED);
            int target = s_select_req_idx;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            int n = s_cand_count;
            s_status.sta_connected = false;
            xSemaphoreGive(s_lock);
            if (n > 0) {
                cur_idx = (target >= 0 && target < n) ? target : 0;
                same_ap_retries = 0;
                tried_blind_alt = false;
                ESP_LOGI(TAG, "Manual Wi-Fi switch requested -> profile #%d", cur_idx + 1);
                xSemaphoreTake(s_wifi_op_lock, portMAX_DELAY);
                (void)esp_wifi_disconnect();
                xSemaphoreGive(s_wifi_op_lock);
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }

        if (pend & EV_FORCE_FAILOVER) {
            xEventGroupClearBits(s_ev, EV_FORCE_FAILOVER | EV_GOT_IP | EV_DISCONNECTED);
            ESP_LOGW(TAG, "L3 comm failure on Wi-Fi #%d; disconnecting to fail over", cur_idx + 1);
            xSemaphoreTake(s_wifi_op_lock, portMAX_DELAY);
            (void)esp_wifi_disconnect();
            xSemaphoreGive(s_wifi_op_lock);
            vTaskDelay(pdMS_TO_TICKS(120));
            /* Skip 3 retries on the broken AP and go straight to smart scan switch */
            same_ap_retries = MAX_RETRY_SAME_AP;
            tried_blind_alt = false;
        }

        if (s_manual_scan) {
            vTaskDelay(pdMS_TO_TICKS(150));
            continue;
        }

        xSemaphoreTake(s_lock, portMAX_DELAY);
        bool connected = s_status.sta_connected;
        int cand_n = s_cand_count;
        xSemaphoreGive(s_lock);

        if (cand_n <= 0) {
            /* No Wi-Fi credentials yet; wait for reload or stop */
            xEventGroupWaitBits(s_ev, EV_RELOAD | EV_STOP, pdFALSE, pdFALSE, pdMS_TO_TICKS(2000));
            continue;
        }

        if (connected) {
            /* Connected & healthy: sleep peacefully until disconnect, reload, or L3 comm failover */
            EventBits_t b = xEventGroupWaitBits(
                s_ev,
                EV_DISCONNECTED | EV_RELOAD | EV_SELECT_PROFILE | EV_FORCE_FAILOVER | EV_STOP,
                pdFALSE, pdFALSE, pdMS_TO_TICKS(5000));
            if (b & EV_STOP) break;
            if (b & (EV_RELOAD | EV_SELECT_PROFILE | EV_FORCE_FAILOVER)) continue;
            if (b & EV_DISCONNECTED) {
                /* Fresh disconnect from a previously working AP -> start 3 retries on it */
                same_ap_retries = 0;
                tried_blind_alt = false;
            }
            continue;
        }

        /* Not connected: Phase A = retry current AP up to 3 times */
        if (same_ap_retries < MAX_RETRY_SAME_AP) {
            ++same_ap_retries;
            if (!apply_candidate_and_connect(cur_idx % cand_n, same_ap_retries)) {
                vTaskDelay(pdMS_TO_TICKS(RETRY_BACKOFF_MS));
                continue;
            }

            EventBits_t res = xEventGroupWaitBits(
                s_ev,
                EV_GOT_IP | EV_DISCONNECTED | EV_RELOAD | EV_SELECT_PROFILE | EV_FORCE_FAILOVER | EV_STOP,
                pdFALSE, pdFALSE, pdMS_TO_TICKS(CONNECT_ATTEMPT_MS));

            if (res & EV_STOP) break;
            if (res & (EV_RELOAD | EV_SELECT_PROFILE)) continue;
            if (res & EV_GOT_IP) {
                same_ap_retries = 0;
                tried_blind_alt = false;
                continue;
            }
            if (res & EV_FORCE_FAILOVER) {
                xEventGroupClearBits(s_ev, EV_FORCE_FAILOVER);
                same_ap_retries = MAX_RETRY_SAME_AP;
                continue;
            }

            /* Attempt failed (disconnect or timeout) */
            if (same_ap_retries < MAX_RETRY_SAME_AP) {
                /* Gentle backoff before next retry (wakes early on reload/failover/stop) */
                xEventGroupWaitBits(s_ev, EV_RELOAD | EV_FORCE_FAILOVER | EV_STOP,
                                    pdFALSE, pdFALSE, pdMS_TO_TICKS(RETRY_BACKOFF_MS));
            }
            continue;
        }

        /* Phase B: 3 retries on cur_idx exhausted -> Smart Active Scan for available saved Wi-Fi! */
        int failed_idx = cur_idx % cand_n;
        int picked = scan_pick_best_candidate(failed_idx);

        if (picked >= 0) {
            cur_idx = picked;
            same_ap_retries = 0;
            tried_blind_alt = false;
            continue;
        }

        /* No saved Wi-Fi visible in scan: try alternate profile once (handles hidden SSIDs),
         * then do a clean interruptible background wait before scanning again. */
        if (cand_n > 1 && !tried_blind_alt) {
            tried_blind_alt = true;
            cur_idx = (failed_idx + 1) % cand_n;
            same_ap_retries = MAX_RETRY_SAME_AP - 1; /* single blind probe */
            ESP_LOGI(TAG, "Probing alternate Wi-Fi #%d in case of hidden SSID", cur_idx + 1);
            continue;
        }

        tried_blind_alt = false;
        EventBits_t w = xEventGroupWaitBits(
            s_ev,
            EV_WAKE_NEEDED | EV_RELOAD | EV_SELECT_PROFILE | EV_FORCE_FAILOVER | EV_STOP,
            pdFALSE, pdFALSE, pdMS_TO_TICKS(IDLE_RESCAN_MS));
        if (w & EV_STOP) break;
        if (w & (EV_RELOAD | EV_SELECT_PROFILE | EV_FORCE_FAILOVER)) continue;
        if (w & EV_WAKE_NEEDED) {
            xEventGroupClearBits(s_ev, EV_WAKE_NEEDED);
            /* On-demand communication wake: scan immediately & try strongest/alternate AP */
            int wake_pick = scan_pick_best_candidate(-1);
            if (wake_pick >= 0) {
                cur_idx = wake_pick;
                same_ap_retries = 0;
            } else {
                cur_idx = (failed_idx + 1) % cand_n;
                same_ap_retries = 0;
            }
        }
    }

    ESP_LOGI(TAG, "Wi-Fi supervisor exiting");
    s_mgr_task = NULL;
    vTaskDelete(NULL);
}

bool agent_net_start(void)
{
    if (s_started) return true;
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        if (!s_lock) return false;
    }
    if (!s_wifi_op_lock) {
        s_wifi_op_lock = xSemaphoreCreateMutex();
        if (!s_wifi_op_lock) return false;
    }
    if (!s_ev) {
        s_ev = xEventGroupCreate();
        if (!s_ev) return false;
    }

    memset(&s_status, 0, sizeof(s_status));
    copy_z(s_status.setup_url, sizeof(s_status.setup_url), "http://mo-agent.local/setup");

    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_netif_init failed: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_event_loop_create_default failed: %s", esp_err_to_name(err));
        return false;
    }

    s_sta_netif = esp_netif_create_default_wifi_sta();
    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&init_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init failed: %s", esp_err_to_name(err));
        return false;
    }

    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL);

    build_wifi_candidates();
    s_start_us = esp_timer_get_time();

    if (s_cand_count > 0) {
        esp_wifi_set_mode(WIFI_MODE_STA);
        esp_wifi_start();
    } else {
        esp_wifi_set_mode(WIFI_MODE_APSTA);
        esp_wifi_start();
        ESP_LOGW(TAG, "No Wi-Fi configured; starting SoftAP fallback");
    }

    s_started = true;
    if (s_cand_count == 0) {
        start_softap_fallback();
    }

    xTaskCreatePinnedToCore(wifi_mgr_task, "mo_wifi_mgr", 6144, NULL, 3, (TaskHandle_t *)&s_mgr_task, 0);
    return true;
}

void agent_net_reload_wifi(void)
{
    if (!s_started) return;
    s_start_us = esp_timer_get_time();
    if (s_ev) {
        xEventGroupSetBits(s_ev, EV_RELOAD);
    }
}

void agent_net_select_profile(int index)
{
    if (!s_started || !s_ev) return;
    s_select_req_idx = (index < 0) ? 0 : index;
    xEventGroupSetBits(s_ev, EV_SELECT_PROFILE | EV_WAKE_NEEDED);
}

void agent_net_select_ssid(const char *ssid)
{
    if (!s_started || !s_ev || !ssid || !ssid[0]) return;
    int found = -1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < s_cand_count; ++i) {
        if (strcmp(s_cands[i].ssid, ssid) == 0) {
            found = i;
            break;
        }
    }
    xSemaphoreGive(s_lock);
    if (found >= 0) {
        agent_net_select_profile(found);
    }
}

bool agent_net_consume_profiles_changed(void)
{
    bool v = s_profiles_changed;
    s_profiles_changed = false;
    return v;
}

void agent_net_ensure_portal_reachable(void)
{
    if (!s_started) return;
    agent_net_status_t st;
    agent_net_get_status(&st);
    if (st.sta_connected || st.ap_active) return;

    int64_t elapsed_us = esp_timer_get_time() - s_start_us;
    if (s_cand_count == 0 || elapsed_us >= 6000000LL) {
        start_softap_fallback();
    }
}

bool agent_net_ensure_connected(uint32_t timeout_ms, const volatile bool *cancel_flag)
{
    if (!s_started) return false;

    agent_net_status_t st;
    agent_net_get_status(&st);
    if (st.sta_connected) return true;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    int n = s_cand_count;
    xSemaphoreGive(s_lock);
    if (n <= 0) return false;

    /* Immediately wake Wi-Fi manager out of any idle sleep */
    if (s_ev) {
        xEventGroupSetBits(s_ev, EV_WAKE_NEEDED);
    }

    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000LL;
    while (esp_timer_get_time() < deadline) {
        if (cancel_flag && *cancel_flag) return false;
        agent_net_get_status(&st);
        if (st.sta_connected) return true;
        xEventGroupWaitBits(s_ev, EV_GOT_IP, pdFALSE, pdFALSE, pdMS_TO_TICKS(150));
        agent_net_get_status(&st);
        if (st.sta_connected) return true;
        /* Defensive yield prevents busy-wait even if EV_GOT_IP races with disconnect */
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    agent_net_get_status(&st);
    return st.sta_connected;
}

void agent_net_report_comm_failure(void)
{
    if (!s_started || !s_ev) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int n = s_cand_count;
    if (n > 1) {
        s_status.sta_connected = false;
    }
    xSemaphoreGive(s_lock);
    if (n > 1) {
        xEventGroupClearBits(s_ev, EV_GOT_IP);
        xEventGroupSetBits(s_ev, EV_FORCE_FAILOVER | EV_WAKE_NEEDED);
    } else {
        xEventGroupSetBits(s_ev, EV_WAKE_NEEDED);
    }
}

int agent_net_scan_ssids(char ssids[][40], int max_count)
{
    if (!s_started || !ssids || max_count <= 0) return 0;

    s_manual_scan = true;
    xSemaphoreTake(s_wifi_op_lock, portMAX_DELAY);

    agent_net_status_t st;
    agent_net_get_status(&st);
    if (!st.sta_connected) {
        (void)esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(60));
    }

    wifi_scan_config_t scan_cfg = {
        .show_hidden = false,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
    };
    esp_err_t err = esp_wifi_scan_start(&scan_cfg, true);
    int out_n = 0;
    if (err == ESP_OK) {
        uint16_t ap_num = 0;
        esp_wifi_scan_get_ap_num(&ap_num);
        if (ap_num > 20) ap_num = 20;
        if (ap_num > 0) {
            wifi_ap_record_t *recs = calloc(ap_num, sizeof(wifi_ap_record_t));
            if (recs) {
                if (esp_wifi_scan_get_ap_records(&ap_num, recs) == ESP_OK) {
                    for (uint16_t i = 0; i < ap_num && out_n < max_count; ++i) {
                        const char *name = (const char *)recs[i].ssid;
                        if (!name[0]) continue;
                        bool dup = false;
                        for (int j = 0; j < out_n; ++j) {
                            if (strcmp(ssids[j], name) == 0) {
                                dup = true;
                                break;
                            }
                        }
                        if (!dup) {
                            copy_z(ssids[out_n], 40, name);
                            ++out_n;
                        }
                    }
                }
                free(recs);
            }
        }
    } else {
        ESP_LOGW(TAG, "Portal Wi-Fi scan failed: %s", esp_err_to_name(err));
    }

    xSemaphoreGive(s_wifi_op_lock);
    s_manual_scan = false;

    if (!st.sta_connected && s_ev) {
        xEventGroupSetBits(s_ev, EV_WAKE_NEEDED);
    }
    return out_n;
}

void agent_net_get_status(agent_net_status_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_status;
    xSemaphoreGive(s_lock);
}

void agent_net_stop(void)
{
    if (!s_started) return;
    s_started = false;
    if (s_ev) xEventGroupSetBits(s_ev, EV_STOP);
    for (int i = 0; i < 40 && s_mgr_task != NULL; ++i) {
        vTaskDelay(pdMS_TO_TICKS(25));
    }
    esp_wifi_stop();
}
