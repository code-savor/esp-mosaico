// SPDX-License-Identifier: Apache-2.0
#include "private/agent_portal.h"
#include "private/agent_net.h"
#include "private/agent_store.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_crt_bundle.h"
#include "esp_err.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "mbedtls/platform_util.h"

#define TAG "mo_portal"
#define PORTAL_IDLE_TIMEOUT_US (180LL * 1000000LL) /* 3 minutes */
#define PORTAL_MAX_BODY_LEN    2560U

static SemaphoreHandle_t s_lock = NULL;
static httpd_handle_t s_httpd = NULL;
static char s_pin[5] = "0000";
static int64_t s_last_activity_us = 0;
static volatile bool s_wifi_reload_pending = false;
static agent_portal_saved_cb_t s_on_saved = NULL;
static void *s_on_saved_ctx = NULL;

static const char s_setup_html[] =
    "<!doctype html><html lang=\"ko\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1,maximum-scale=1\">"
    "<title>Mo Agent Setup</title><style>"
    "*{box-sizing:border-box}body{margin:0;background:#0b0f17;color:#e5eefb;"
    "font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,sans-serif;padding:16px}"
    ".wrap{max-width:460px;margin:0 auto}.hdr{text-align:center;margin-bottom:14px}"
    ".hdr h1{margin:0;font-size:22px;color:#38bdf8}.hdr p{margin:4px 0 0;font-size:13px;color:#8ea0b8}"
    ".card{background:#131b29;border:1px solid #223047;border-radius:14px;padding:14px;margin-bottom:12px}"
    ".card h2{margin:0 0 10px;font-size:15px;color:#38bdf8;display:flex;justify-content:space-between;align-items:center}"
    "label{display:block;font-size:13px;font-weight:600;color:#9fb2cc;margin:10px 0 5px}"
    "label:first-child{margin-top:0}"
    "input[type=text],input[type=password],select,textarea{width:100%;background:#0c121d;color:#f1f5f9;"
    "border:1px solid #2a3a54;border-radius:10px;padding:11px 12px;font-size:16px;outline:none}"
    "input:focus,select:focus,textarea:focus{border-color:#38bdf8}"
    ".pin{font-size:24px;letter-spacing:8px;text-align:center;font-weight:700;color:#fbbf24}"
    ".row{display:flex;gap:8px;align-items:center}.row input{flex:1}"
    ".btn-sm{background:#1e293b;color:#cbd5e1;border:1px solid #334155;border-radius:10px;"
    "padding:9px 12px;font-size:13px;white-space:nowrap;cursor:pointer}"
    ".seg{display:grid;grid-template-columns:repeat(4,1fr);gap:6px}"
    ".seg button{background:#0c121d;color:#94a3b8;border:1px solid #2a3a54;border-radius:9px;"
    "padding:10px 4px;font-size:13px;font-weight:600;cursor:pointer}"
    ".seg button.on{background:#0369a1;color:#fff;border-color:#38bdf8}"
    ".togs{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-top:10px}"
    ".tog{display:flex;align-items:center;justify-content:space-between;background:#0c121d;"
    "border:1px solid #2a3a54;border-radius:10px;padding:10px 12px;font-size:14px}"
    ".tog input{width:20px;height:20px;accent-color:#38bdf8}"
    ".chips{display:flex;flex-wrap:wrap;gap:6px;margin-top:8px}"
    ".chip{background:#0f2238;color:#7dd3fc;border:1px solid #0284c7;border-radius:99px;"
    "padding:6px 11px;font-size:12px;cursor:pointer}"
    ".badge{display:inline-block;margin-top:6px;padding:4px 9px;border-radius:99px;"
    "font-size:12px;background:#102a22;color:#34d399;border:1px solid #166534}"
    ".badge.warn{background:#2d1f0d;color:#fbbf24;border-color:#854d0e}"
    ".acts{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin-top:14px}"
    ".btn{border:none;border-radius:12px;padding:14px;font-size:15px;font-weight:700;cursor:pointer}"
    ".btn-test{background:#1e293b;color:#38bdf8;border:1px solid #38bdf8}"
    ".btn-save{background:#0284c7;color:#fff}.btn:disabled{opacity:.5}"
    ".msg{margin-top:12px;padding:12px;border-radius:10px;font-size:14px;display:none;line-height:1.45}"
    ".msg.ok{display:block;background:#0f291e;border:1px solid #16a34a;color:#86efac}"
    ".msg.err{display:block;background:#2f1318;border:1px solid #dc2626;color:#fca5a5}"
    ".hint{font-size:12px;color:#64748b;margin-top:5px;line-height:1.4}.hide{display:none}"
    "</style></head><body><div class=\"wrap\">"
    "<div class=\"hdr\"><h1>Mo Agent Setup</h1><p id=\"net\">연결 정보 확인 중...</p></div>"
    "<div class=\"card\"><label for=\"pin\">기기에 표시된 4자리 PIN</label>"
    "<input id=\"pin\" class=\"pin\" type=\"text\" inputmode=\"numeric\" maxlength=\"4\" placeholder=\"0000\" autocomplete=\"off\">"
    "</div>"
    "<div class=\"card\"><h2><span>Wi-Fi 네트워크 (집 · 핫스팟)</span>"
    "<button type=\"button\" class=\"btn-sm\" id=\"btn_scan\">주변 스캔</button></h2>"
    "<div id=\"scan_list\" class=\"chips\"></div>"
    "<label for=\"wifi_ssid\">Wi-Fi 1 (기본 · 예: 집 공유기)</label>"
    "<input id=\"wifi_ssid\" type=\"text\" placeholder=\"비워두면 기기 기본 Wi-Fi 사용\" autocomplete=\"off\" autocapitalize=\"off\">"
    "<label for=\"wifi_pass\">Wi-Fi 1 비밀번호</label>"
    "<input id=\"wifi_pass\" type=\"password\" placeholder=\"변경 시에만 입력 (비워두면 유지)\" autocomplete=\"off\">"
    "<label for=\"wifi2_ssid\">Wi-Fi 2 (보조 · 예: 폰 핫스팟)</label>"
    "<input id=\"wifi2_ssid\" type=\"text\" placeholder=\"이동 시 자동 연결할 핫스팟 이름\" autocomplete=\"off\" autocapitalize=\"off\">"
    "<label for=\"wifi2_pass\">Wi-Fi 2 비밀번호</label>"
    "<input id=\"wifi2_pass\" type=\"password\" placeholder=\"변경 시에만 입력 (비워두면 유지)\" autocomplete=\"off\">"
    "<div class=\"hint\">Wi-Fi 1이 잡히지 않으면 자동으로 Wi-Fi 2(핫스팟)에 연결합니다. 스캔 결과 탭 시 활성 입력칸에 채워집니다.</div></div>"
    "<div class=\"card\"><h2><span>AI API 토큰</span></h2>"
    "<label for=\"provider\">AI Provider</label>"
    "<select id=\"provider\"><option value=\"openai\">OpenAI (ChatGPT)</option>"
    "<option value=\"anthropic\" disabled>Anthropic Claude (추후 지원)</option>"
    "<option value=\"gemini\" disabled>Google Gemini (추후 지원)</option></select>"
    "<label for=\"api_key\">API Token</label>"
    "<div class=\"row\"><input id=\"api_key\" type=\"password\" placeholder=\"sk-proj-...\" autocomplete=\"off\" autocapitalize=\"off\" spellcheck=\"false\">"
    "<button type=\"button\" class=\"btn-sm\" id=\"eye\">보기</button></div>"
    "<div id=\"key_badge\" class=\"badge warn\">토큰 미등록</div>"
    "<div class=\"hint\">토큰·비밀번호는 기기 내부 NVS에만 저장되며 외부로 노출되지 않습니다.</div></div>"
    "<div class=\"card\"><h2><span>모델 · 추론 · 음성</span></h2>"
    "<label for=\"model_sel\">모델 선택</label>"
    "<select id=\"model_sel\">"
    "<option value=\"gpt-6-luna\">gpt-6-luna (기본)</option>"
    "<option value=\"gpt-5-mini\">gpt-5-mini</option>"
    "<option value=\"gpt-5.2\">gpt-5.2</option>"
    "<option value=\"gpt-5-nano\">gpt-5-nano</option>"
    "<option value=\"gpt-4.1-mini\">gpt-4.1-mini</option>"
    "<option value=\"custom\">직접 입력 (Custom Model ID)</option></select>"
    "<div id=\"custom_box\" class=\"hide\"><label for=\"custom_model\">Custom Model ID</label>"
    "<input id=\"custom_model\" type=\"text\" placeholder=\"예: gpt-6-luna\" autocomplete=\"off\" autocapitalize=\"off\"></div>"
    "<label>추론 강도 (Reasoning Effort)</label>"
    "<div class=\"seg\" id=\"rseg\">"
    "<button type=\"button\" data-v=\"none\">none</button>"
    "<button type=\"button\" data-v=\"low\" class=\"on\">low</button>"
    "<button type=\"button\" data-v=\"medium\">medium</button>"
    "<button type=\"button\" data-v=\"high\">high</button></div>"
    "<label for=\"voice\">음성 답변 보이스 (TTS)</label>"
    "<select id=\"voice\"><option value=\"coral\">coral (자연스러움)</option>"
    "<option value=\"alloy\">alloy</option><option value=\"nova\">nova</option><option value=\"sage\">sage</option></select>"
    "<div class=\"togs\">"
    "<label class=\"tog\"><span>TTS 음성</span><input id=\"tts\" type=\"checkbox\" checked></label>"
    "<label class=\"tog\"><span>카메라 ON</span><input id=\"cam\" type=\"checkbox\"></label></div>"
    "<label for=\"prompt\">System Prompt</label>"
    "<textarea id=\"prompt\" rows=\"3\" maxlength=\"480\"></textarea></div>"
    "<div class=\"acts\"><button type=\"button\" class=\"btn btn-test\" id=\"btn_test\">연결 테스트</button>"
    "<button type=\"button\" class=\"btn btn-save\" id=\"btn_save\">저장 &amp; 적용</button></div>"
    "<div id=\"msg\" class=\"msg\"></div></div>"
    "<script>"
    "const $=id=>document.getElementById(id);"
    "const presets=['gpt-6-luna','gpt-5-mini','gpt-5.2','gpt-5-nano','gpt-4.1-mini'];"
    "let reasoning='low',lastSsidInput='wifi_ssid';"
    "$('wifi_ssid').onfocus=()=>lastSsidInput='wifi_ssid';"
    "$('wifi2_ssid').onfocus=()=>lastSsidInput='wifi2_ssid';"
    "function setR(v){reasoning=v;document.querySelectorAll('#rseg button').forEach(b=>b.classList.toggle('on',b.dataset.v===v));}"
    "document.querySelectorAll('#rseg button').forEach(b=>b.onclick=()=>setR(b.dataset.v));"
    "$('model_sel').onchange=()=>$('custom_box').classList.toggle('hide',$('model_sel').value!=='custom');"
    "$('eye').onclick=()=>{const i=$('api_key');const s=i.type==='password';i.type=s?'text':'password';$('eye').textContent=s?'숨김':'보기';};"
    "function showMsg(ok,t){const m=$('msg');m.className='msg '+(ok?'ok':'err');m.textContent=t;}"
    "function getModel(){return $('model_sel').value==='custom'?$('custom_model').value.trim():$('model_sel').value;}"
    "function buildParams(){"
    "const p=new URLSearchParams();"
    "p.set('pin',$('pin').value.trim());"
    "p.set('provider',$('provider').value);"
    "p.set('api_key',$('api_key').value.trim());"
    "p.set('model',getModel());"
    "p.set('reasoning',reasoning);"
    "p.set('voice',$('voice').value);"
    "p.set('tts',$('tts').checked?'1':'0');"
    "p.set('cam',$('cam').checked?'1':'0');"
    "p.set('prompt',$('prompt').value.trim());"
    "p.set('wifi_ssid',$('wifi_ssid').value.trim());"
    "p.set('wifi_pass',$('wifi_pass').value);"
    "p.set('wifi2_ssid',$('wifi2_ssid').value.trim());"
    "p.set('wifi2_pass',$('wifi2_pass').value);"
    "return p;}"
    "async function loadCfg(){"
    "try{const r=await fetch('/api/config');const d=await r.json();"
    "$('net').textContent=(d.sta?'Wi-Fi: ':'AP: ')+(d.ssid||'연결 대기')+(d.ip?' ('+d.ip+')':'');"
    "if(d.has_key){$('key_badge').className='badge';$('key_badge').textContent='저장됨: '+d.key_hint+' (비워두면 유지)';}"
    "if(d.wifi_ssid)$('wifi_ssid').value=d.wifi_ssid;"
    "if(d.wifi2_ssid)$('wifi2_ssid').value=d.wifi2_ssid;"
    "if(presets.includes(d.model)){$('model_sel').value=d.model;$('custom_box').classList.add('hide');}"
    "else if(d.model){$('model_sel').value='custom';$('custom_model').value=d.model;$('custom_box').classList.remove('hide');}"
    "if(d.reasoning)setR(d.reasoning);"
    "if(d.voice)$('voice').value=d.voice;"
    "$('tts').checked=!!d.tts;$('cam').checked=!!d.cam;"
    "if(d.prompt)$('prompt').value=d.prompt;"
    "}catch(e){$('net').textContent='설정 불러오기 실패';}}"
    "$('btn_scan').onclick=async()=>{"
    "const b=$('btn_scan');b.disabled=true;b.textContent='스캔 중...';"
    "try{const r=await fetch('/api/wifi_scan');const d=await r.json();"
    "const box=$('scan_list');box.innerHTML='';"
    "if(!d.ssids||!d.ssids.length){box.textContent='검색된 2.4GHz Wi-Fi가 없습니다.';}"
    "else{d.ssids.forEach(s=>{const c=document.createElement('button');c.type='button';c.className='chip';c.textContent=s;"
    "c.onclick=()=>{$(lastSsidInput).value=s;$(lastSsidInput==='wifi_ssid'?'wifi_pass':'wifi2_pass').focus();};box.appendChild(c);});}"
    "}catch(e){showMsg(false,'Wi-Fi 스캔 실패');}finally{b.disabled=false;b.textContent='주변 스캔';}};"
    "async function postApi(url,btn,label){"
    "if($('pin').value.trim().length!==4){showMsg(false,'기기에 표시된 4자리 PIN을 먼저 입력해 주세요.');$('pin').focus();return;}"
    "btn.disabled=true;btn.textContent='처리 중...';showMsg(true,'요청 중입니다...');"
    "try{const r=await fetch(url,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:buildParams().toString()});"
    "const d=await r.json();showMsg(!!d.ok,d.message||(d.ok?'완료되었습니다.':'오류가 발생했습니다.'));"
    "if(url==='/api/save'&&d.ok){$('api_key').value='';$('wifi_pass').value='';$('wifi2_pass').value='';$('key_badge').className='badge';$('key_badge').textContent='저장 완료 · 기기에 적용됨';}"
    "}catch(e){showMsg(false,'기기 통신 실패: Wi-Fi 연결을 확인해 주세요.');}"
    "finally{btn.disabled=false;btn.textContent=label;}}"
    "$('btn_test').onclick=()=>postApi('/api/test',$('btn_test'),'연결 테스트');"
    "$('btn_save').onclick=()=>postApi('/api/save',$('btn_save'),'저장 & 적용');"
    "loadCfg();</script></body></html>";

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

static void touch_activity(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_last_activity_us = esp_timer_get_time();
    xSemaphoreGive(s_lock);
}

static bool pin_matches(const char *candidate)
{
    if (!candidate || strlen(candidate) != 4U) return false;
    uint8_t diff = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < 4; ++i) {
        diff |= (uint8_t)(candidate[i] ^ s_pin[i]);
    }
    xSemaphoreGive(s_lock);
    return diff == 0U;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool form_get_param(const char *body, const char *key, char *dst, size_t cap)
{
    if (!body || !key || !dst || cap == 0U) return false;
    dst[0] = '\0';
    size_t key_len = strlen(key);
    const char *p = body;

    while (*p) {
        const char *amp = strchr(p, '&');
        size_t pair_len = amp ? (size_t)(amp - p) : strlen(p);
        const char *eq = memchr(p, '=', pair_len);
        if (eq && (size_t)(eq - p) == key_len && memcmp(p, key, key_len) == 0) {
            const char *v = eq + 1;
            const char *vend = p + pair_len;
            size_t out = 0;
            while (v < vend && out + 1U < cap) {
                if (*v == '+') {
                    dst[out++] = ' ';
                    ++v;
                } else if (*v == '%' && (v + 2) < vend) {
                    int hi = hex_val(v[1]);
                    int lo = hex_val(v[2]);
                    if (hi >= 0 && lo >= 0) {
                        dst[out++] = (char)((hi << 4) | lo);
                        v += 3;
                    } else {
                        dst[out++] = *v++;
                    }
                } else {
                    dst[out++] = *v++;
                }
            }
            dst[out] = '\0';
            return true;
        }
        if (!amp) break;
        p = amp + 1;
    }
    return false;
}

static void json_escape_append(char *dst, size_t cap, size_t *pos, const char *src)
{
    if (!dst || !pos || !src) return;
    while (*src && *pos + 6U < cap) {
        unsigned char c = (unsigned char)*src++;
        if (c == '"' || c == '\\') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = (char)c;
        } else if (c == '\n') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 'n';
        } else if (c == '\r') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 'r';
        } else if (c == '\t') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = 't';
        } else if (c < 0x20U) {
            /* skip control chars */
        } else {
            dst[(*pos)++] = (char)c;
        }
    }
    dst[*pos] = '\0';
}

static void json_append_raw(char *dst, size_t cap, size_t *pos, const char *raw)
{
    if (!dst || !pos || !raw) return;
    size_t n = strlen(raw);
    if (*pos + n >= cap) {
        n = (cap > *pos + 1U) ? (cap - *pos - 1U) : 0U;
    }
    if (n > 0U) {
        memcpy(dst + *pos, raw, n);
        *pos += n;
    }
    dst[*pos] = '\0';
}

static esp_err_t send_json_reply(httpd_req_t *req, const char *status, bool ok, int code, const char *msg)
{
    char buf[320];
    size_t pos = 0;
    char head[64];
    snprintf(head, sizeof(head), "{\"ok\":%s,\"status\":%d,\"message\":\"", ok ? "true" : "false", code);
    json_append_raw(buf, sizeof(buf), &pos, head);
    json_escape_append(buf, sizeof(buf), &pos, msg ? msg : "");
    json_append_raw(buf, sizeof(buf), &pos, "\"}");

    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
}

static bool recv_body(httpd_req_t *req, char *buf, size_t cap)
{
    if (req->content_len == 0 || (size_t)req->content_len >= cap) {
        return false;
    }
    size_t total = 0;
    while (total < (size_t)req->content_len) {
        int r = httpd_req_recv(req, buf + total, (size_t)req->content_len - total);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            return false;
        }
        total += (size_t)r;
    }
    buf[total] = '\0';
    return true;
}

static agent_reasoning_t parse_reasoning(const char *s)
{
    if (!s) return AGENT_REASON_LOW;
    if (strcmp(s, "none") == 0) return AGENT_REASON_NONE;
    if (strcmp(s, "medium") == 0) return AGENT_REASON_MEDIUM;
    if (strcmp(s, "high") == 0) return AGENT_REASON_HIGH;
    return AGENT_REASON_LOW;
}

static esp_err_t handle_get_setup(httpd_req_t *req)
{
    touch_activity();
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, s_setup_html, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t handle_get_wifi_scan(httpd_req_t *req)
{
    touch_activity();
    char ssids[10][40];
    int count = agent_net_scan_ssids(ssids, 10);

    char out[768];
    size_t pos = 0;
    out[0] = '\0';
    json_append_raw(out, sizeof(out), &pos, "{\"ssids\":[");
    for (int i = 0; i < count; ++i) {
        if (i > 0) json_append_raw(out, sizeof(out), &pos, ",");
        json_append_raw(out, sizeof(out), &pos, "\"");
        json_escape_append(out, sizeof(out), &pos, ssids[i]);
        json_append_raw(out, sizeof(out), &pos, "\"");
    }
    json_append_raw(out, sizeof(out), &pos, "]}");

    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t handle_get_config(httpd_req_t *req)
{
    touch_activity();
    agent_persisted_cfg_t cfg;
    agent_store_get(&cfg);
    agent_net_status_t net;
    agent_net_get_status(&net);

    char hint[32];
    agent_store_key_hint(hint, sizeof(hint));
    bool has_key = (cfg.api_key[0] != '\0');
    /* Never expose raw api_key or Wi-Fi passwords outside this function */
    mbedtls_platform_zeroize(cfg.api_key, sizeof(cfg.api_key));
    mbedtls_platform_zeroize(cfg.wifi_pass, sizeof(cfg.wifi_pass));
    mbedtls_platform_zeroize(cfg.wifi2_pass, sizeof(cfg.wifi2_pass));

    char *out = malloc(1792);
    if (!out) {
        return httpd_resp_send_500(req);
    }
    size_t pos = 0;
    out[0] = '\0';

    json_append_raw(out, 1792, &pos, "{\"provider\":\"");
    json_escape_append(out, 1792, &pos, cfg.provider);
    json_append_raw(out, 1792, &pos, "\",\"has_key\":");
    json_append_raw(out, 1792, &pos, has_key ? "true" : "false");
    json_append_raw(out, 1792, &pos, ",\"key_hint\":\"");
    json_escape_append(out, 1792, &pos, hint);
    json_append_raw(out, 1792, &pos, "\",\"model\":\"");
    json_escape_append(out, 1792, &pos, cfg.model);
    json_append_raw(out, 1792, &pos, "\",\"reasoning\":\"");
    json_escape_append(out, 1792, &pos, agent_reasoning_name(cfg.reasoning));
    json_append_raw(out, 1792, &pos, "\",\"voice\":\"");
    json_escape_append(out, 1792, &pos, cfg.tts_voice);
    json_append_raw(out, 1792, &pos, "\",\"tts\":");
    json_append_raw(out, 1792, &pos, cfg.tts_enabled ? "true" : "false");
    json_append_raw(out, 1792, &pos, ",\"cam\":");
    json_append_raw(out, 1792, &pos, cfg.cam_enabled ? "true" : "false");
    json_append_raw(out, 1792, &pos, ",\"prompt\":\"");
    json_escape_append(out, 1792, &pos, cfg.system_prompt);
    json_append_raw(out, 1792, &pos, "\",\"wifi_ssid\":\"");
    json_escape_append(out, 1792, &pos, cfg.wifi_ssid);
    json_append_raw(out, 1792, &pos, "\",\"wifi2_ssid\":\"");
    json_escape_append(out, 1792, &pos, cfg.wifi2_ssid);
    json_append_raw(out, 1792, &pos, "\",\"sta\":");
    json_append_raw(out, 1792, &pos, net.sta_connected ? "true" : "false");
    json_append_raw(out, 1792, &pos, ",\"ssid\":\"");
    json_escape_append(out, 1792, &pos, net.ssid);
    json_append_raw(out, 1792, &pos, "\",\"ip\":\"");
    json_escape_append(out, 1792, &pos, net.ip_str);
    json_append_raw(out, 1792, &pos, "\"}");

    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t res = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    free(out);
    return res;
}

static esp_err_t handle_post_test(httpd_req_t *req)
{
    touch_activity();
    char *body = malloc(PORTAL_MAX_BODY_LEN);
    if (!body) {
        return send_json_reply(req, "500 Internal Server Error", false, 500, "메모리가 부족합니다.");
    }
    if (!recv_body(req, body, PORTAL_MAX_BODY_LEN)) {
        mbedtls_platform_zeroize(body, PORTAL_MAX_BODY_LEN);
        free(body);
        return send_json_reply(req, "400 Bad Request", false, 400, "요청 본문이 비어 있거나 너무 큽니다.");
    }

    char pin[12] = {0};
    form_get_param(body, "pin", pin, sizeof(pin));
    if (!pin_matches(pin)) {
        mbedtls_platform_zeroize(body, PORTAL_MAX_BODY_LEN);
        free(body);
        return send_json_reply(req, "403 Forbidden", false, 403, "PIN 번호가 일치하지 않습니다.");
    }

    char key[AGENT_API_KEY_MAX] = {0};
    form_get_param(body, "api_key", key, sizeof(key));
    mbedtls_platform_zeroize(body, PORTAL_MAX_BODY_LEN);
    free(body);

    if (!key[0]) {
        agent_persisted_cfg_t cur;
        agent_store_get(&cur);
        copy_z(key, sizeof(key), cur.api_key);
        mbedtls_platform_zeroize(&cur, sizeof(cur));
    }
    if (!key[0]) {
        return send_json_reply(req, "400 Bad Request", false, 400, "테스트할 API 토큰을 입력해 주세요.");
    }

    agent_net_status_t net;
    agent_net_get_status(&net);
    if (!net.sta_connected) {
        mbedtls_platform_zeroize(key, sizeof(key));
        return send_json_reply(
            req, "503 Service Unavailable", false, 0,
            "기기 Wi-Fi 인터넷에 연결되지 않아 테스트할 수 없습니다. [저장 & 적용]은 가능합니다.");
    }

    char auth_hdr[AGENT_API_KEY_MAX + 16];
    snprintf(auth_hdr, sizeof(auth_hdr), "Bearer %s", key);
    mbedtls_platform_zeroize(key, sizeof(key));

    esp_http_client_config_t hc_cfg = {
        .url = "https://api.openai.com/v1/models",
        .method = HTTP_METHOD_GET,
        .timeout_ms = 10000,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&hc_cfg);
    if (!client) {
        mbedtls_platform_zeroize(auth_hdr, sizeof(auth_hdr));
        return send_json_reply(req, "500 Internal Server Error", false, 500, "HTTP 클라이언트 초기화 실패");
    }

    esp_http_client_set_header(client, "Authorization", auth_hdr);
    esp_http_client_set_header(client, "Accept", "application/json");
    esp_err_t err = esp_http_client_open(client, 0);
    int status = 0;
    if (err == ESP_OK) {
        (void)esp_http_client_fetch_headers(client);
        status = esp_http_client_get_status_code(client);
        esp_http_client_close(client);
    } else {
        ESP_LOGW(TAG, "OpenAI test connection error: %s", esp_err_to_name(err));
    }
    esp_http_client_cleanup(client);
    mbedtls_platform_zeroize(auth_hdr, sizeof(auth_hdr));

    ESP_LOGI(TAG, "OpenAI token test result: HTTP %d", status);
    if (status == 200) {
        return send_json_reply(req, "200 OK", true, 200, "OpenAI API 연결 성공! 토큰이 정상입니다.");
    }
    if (status == 401) {
        return send_json_reply(req, "200 OK", false, 401, "인증 실패 (401): API 토큰을 다시 확인해 주세요.");
    }
    if (status == 429) {
        return send_json_reply(req, "200 OK", false, 429, "요청 한도 초과 또는 크레딧 부족 (429)");
    }
    if (status > 0) {
        char msg[96];
        snprintf(msg, sizeof(msg), "OpenAI 응답 오류 (HTTP %d)", status);
        return send_json_reply(req, "200 OK", false, status, msg);
    }
    return send_json_reply(req, "200 OK", false, 0, "OpenAI 서버에 연결할 수 없습니다. 인터넷 상태를 확인해 주세요.");
}

static esp_err_t handle_post_save(httpd_req_t *req)
{
    touch_activity();
    char *body = malloc(PORTAL_MAX_BODY_LEN);
    if (!body) {
        return send_json_reply(req, "500 Internal Server Error", false, 500, "메모리가 부족합니다.");
    }
    if (!recv_body(req, body, PORTAL_MAX_BODY_LEN)) {
        mbedtls_platform_zeroize(body, PORTAL_MAX_BODY_LEN);
        free(body);
        return send_json_reply(req, "400 Bad Request", false, 400, "요청 본문이 비어 있거나 너무 큽니다.");
    }

    char pin[12] = {0};
    form_get_param(body, "pin", pin, sizeof(pin));
    if (!pin_matches(pin)) {
        mbedtls_platform_zeroize(body, PORTAL_MAX_BODY_LEN);
        free(body);
        return send_json_reply(req, "403 Forbidden", false, 403, "PIN 번호가 일치하지 않습니다.");
    }

    agent_persisted_cfg_t cfg;
    agent_store_get(&cfg);

    bool wifi_changed = false;
    char val[AGENT_PROMPT_MAX];
    if (form_get_param(body, "provider", val, sizeof(val)) && val[0]) {
        copy_z(cfg.provider, sizeof(cfg.provider), val);
    }
    if (form_get_param(body, "api_key", val, sizeof(val)) && val[0]) {
        copy_z(cfg.api_key, sizeof(cfg.api_key), val);
    }
    if (form_get_param(body, "model", val, sizeof(val)) && val[0]) {
        copy_z(cfg.model, sizeof(cfg.model), val);
    }
    if (form_get_param(body, "reasoning", val, sizeof(val)) && val[0]) {
        cfg.reasoning = parse_reasoning(val);
    }
    if (form_get_param(body, "voice", val, sizeof(val)) && val[0]) {
        copy_z(cfg.tts_voice, sizeof(cfg.tts_voice), val);
    }
    if (form_get_param(body, "tts", val, sizeof(val))) {
        cfg.tts_enabled = (val[0] == '1' || val[0] == 't' || val[0] == 'T');
    }
    if (form_get_param(body, "cam", val, sizeof(val))) {
        cfg.cam_enabled = (val[0] == '1' || val[0] == 't' || val[0] == 'T');
    }
    if (form_get_param(body, "prompt", val, sizeof(val)) && val[0]) {
        copy_z(cfg.system_prompt, sizeof(cfg.system_prompt), val);
    }

    /* Wi-Fi 1 (primary / home) */
    if (form_get_param(body, "wifi_ssid", val, sizeof(val))) {
        bool ssid_diff = (strcmp(cfg.wifi_ssid, val) != 0);
        if (ssid_diff) {
            copy_z(cfg.wifi_ssid, sizeof(cfg.wifi_ssid), val);
            wifi_changed = true;
            if (!val[0]) cfg.wifi_pass[0] = '\0';
        }
        if (form_get_param(body, "wifi_pass", val, sizeof(val)) && val[0]) {
            copy_z(cfg.wifi_pass, sizeof(cfg.wifi_pass), val);
            wifi_changed = true;
        }
    }
    /* Wi-Fi 2 (backup / hotspot) */
    if (form_get_param(body, "wifi2_ssid", val, sizeof(val))) {
        bool ssid_diff = (strcmp(cfg.wifi2_ssid, val) != 0);
        if (ssid_diff) {
            copy_z(cfg.wifi2_ssid, sizeof(cfg.wifi2_ssid), val);
            wifi_changed = true;
            if (!val[0]) cfg.wifi2_pass[0] = '\0';
        }
        if (form_get_param(body, "wifi2_pass", val, sizeof(val)) && val[0]) {
            copy_z(cfg.wifi2_pass, sizeof(cfg.wifi2_pass), val);
            wifi_changed = true;
        }
    }

    mbedtls_platform_zeroize(val, sizeof(val));
    mbedtls_platform_zeroize(body, PORTAL_MAX_BODY_LEN);
    free(body);

    if (!cfg.api_key[0] && !wifi_changed) {
        mbedtls_platform_zeroize(&cfg, sizeof(cfg));
        return send_json_reply(req, "400 Bad Request", false, 400, "API 토큰을 입력해 주세요.");
    }

    bool saved = agent_store_save(&cfg);
    mbedtls_platform_zeroize(&cfg, sizeof(cfg));
    if (!saved) {
        return send_json_reply(req, "500 Internal Server Error", false, 500, "NVS 설정 저장에 실패했습니다.");
    }

    if (wifi_changed) {
        s_wifi_reload_pending = true;
    }

    esp_err_t res = send_json_reply(
        req, "200 OK", true, 200,
        wifi_changed
            ? "저장 완료! 새 Wi-Fi 네트워크로 연결을 전환합니다."
            : "저장 완료! Mo Agent 기기 화면에 즉시 적용되었습니다.");

    if (s_on_saved) {
        s_on_saved(s_on_saved_ctx);
    }
    return res;
}

bool agent_portal_start(agent_portal_saved_cb_t on_saved, void *ctx)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        if (!s_lock) return false;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_on_saved = on_saved;
    s_on_saved_ctx = ctx;
    if (s_httpd) {
        s_last_activity_us = esp_timer_get_time();
        xSemaphoreGive(s_lock);
        return true;
    }

    uint32_t pin_num = esp_random() % 10000U;
    snprintf(s_pin, sizeof(s_pin), "%04lu", (unsigned long)pin_num);
    s_last_activity_us = esp_timer_get_time();
    xSemaphoreGive(s_lock);

    agent_net_ensure_portal_reachable();

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.stack_size = 10240;
    cfg.max_uri_handlers = 8;
    cfg.lru_purge_enable = true;

    httpd_handle_t server = NULL;
    esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
        return false;
    }

    static const httpd_uri_t uri_root = {
        .uri = "/", .method = HTTP_GET, .handler = handle_get_setup
    };
    static const httpd_uri_t uri_setup = {
        .uri = "/setup", .method = HTTP_GET, .handler = handle_get_setup
    };
    static const httpd_uri_t uri_cfg = {
        .uri = "/api/config", .method = HTTP_GET, .handler = handle_get_config
    };
    static const httpd_uri_t uri_scan = {
        .uri = "/api/wifi_scan", .method = HTTP_GET, .handler = handle_get_wifi_scan
    };
    static const httpd_uri_t uri_test = {
        .uri = "/api/test", .method = HTTP_POST, .handler = handle_post_test
    };
    static const httpd_uri_t uri_save = {
        .uri = "/api/save", .method = HTTP_POST, .handler = handle_post_save
    };

    httpd_register_uri_handler(server, &uri_root);
    httpd_register_uri_handler(server, &uri_setup);
    httpd_register_uri_handler(server, &uri_cfg);
    httpd_register_uri_handler(server, &uri_scan);
    httpd_register_uri_handler(server, &uri_test);
    httpd_register_uri_handler(server, &uri_save);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_httpd = server;
    xSemaphoreGive(s_lock);

    agent_net_status_t net;
    agent_net_get_status(&net);
    ESP_LOGI(TAG, "Setup portal active at %s (4-digit PIN generated)", net.setup_url);
    return true;
}

void agent_portal_stop(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    httpd_handle_t server = s_httpd;
    s_httpd = NULL;
    memcpy(s_pin, "0000", 5);
    xSemaphoreGive(s_lock);

    if (server) {
        httpd_stop(server);
        ESP_LOGI(TAG, "Setup portal stopped");
    }
    agent_net_stop_softap();
}

bool agent_portal_is_active(void)
{
    if (!s_lock) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool active = (s_httpd != NULL);
    xSemaphoreGive(s_lock);
    return active;
}

void agent_portal_get_pin(char out[5])
{
    if (!out) return;
    if (!s_lock) {
        memcpy(out, "0000", 5);
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(out, s_pin, 5);
    xSemaphoreGive(s_lock);
}

bool agent_portal_consume_wifi_reload(void)
{
    bool v = s_wifi_reload_pending;
    s_wifi_reload_pending = false;
    return v;
}

bool agent_portal_tick(void)
{
    if (!agent_portal_is_active()) return false;

    agent_net_ensure_portal_reachable();

    xSemaphoreTake(s_lock, portMAX_DELAY);
    int64_t idle_us = esp_timer_get_time() - s_last_activity_us;
    xSemaphoreGive(s_lock);

    if (idle_us >= PORTAL_IDLE_TIMEOUT_US) {
        ESP_LOGI(TAG, "Setup portal idle timeout (3m); closing");
        agent_portal_stop();
        return true;
    }
    return false;
}
