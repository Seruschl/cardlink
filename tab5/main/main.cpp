// CardLink for M5Stack Tab5 – screen and keyboard of the Cardputer Zero.
// With the Tab5 Keyboard: landscape, image fills the screen, controlled from the keyboard (I2C 0x6D).
// Without keyboard: portrait with on-screen keyboard. Switches automatically when (un)plugged.
// Speaks the same HTTP protocol as the Android app (see README).
//
// Copyright (C) 2026 CardLink contributors – GPL-3.0-or-later

#include <M5Unified.h>
#include <string>
#include <vector>
#include <cstring>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_hosted.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_heap_caps.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "miniz.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_attr.h"

static const char* TAG = "cardlink";
static constexpr const char* VERSION = "1.6.0";

// ---------------------------------------------------------------- Colours
static uint32_t C_BG, C_PANEL, C_LINE, C_FG, C_DIM, C_ACC, C_BAD, C_OK;

// ---------------------------------------------------------------- Settings
struct Config {
    std::string ssid, pass;
    std::string host;          // address of the Cardputer, set in the menu
    int port = 8822;
    std::string token;         // on the Cardputer: cat ~/.config/cardlink/token
    int rot = 3;   // display rotation in landscape (3 = right way up with the Tab5 Keyboard)
    int prot = 0;  // display rotation in portrait (without keyboard)
    int lang = 1;  // 0 = German, 1 = English
};
static Config cfg;
static bool lang_en() { return cfg.lang == 1; }
#define T(de, en) (lang_en() ? (en) : (de))
static SemaphoreHandle_t cfg_mtx;
static volatile int cfg_gen = 0;  // increases on every change -> reconnect

static std::string nvs_str(nvs_handle_t h, const char* k, const std::string& def) {
    size_t n = 0;
    if (nvs_get_str(h, k, nullptr, &n) != ESP_OK || n == 0) return def;
    std::string s(n, '\0');
    nvs_get_str(h, k, s.data(), &n);
    s.resize(n ? n - 1 : 0);
    return s;
}

static void cfg_load() {
    nvs_handle_t h;
    if (nvs_open("cardlink", NVS_READONLY, &h) != ESP_OK) return;
    cfg.ssid = nvs_str(h, "ssid", cfg.ssid);
    cfg.pass = nvs_str(h, "pass", cfg.pass);
    cfg.host = nvs_str(h, "host", cfg.host);
    cfg.token = nvs_str(h, "token", cfg.token);
    int32_t p;
    if (nvs_get_i32(h, "port", &p) == ESP_OK) cfg.port = p;
    if (nvs_get_i32(h, "rot", &p) == ESP_OK) cfg.rot = p;
    if (nvs_get_i32(h, "prot", &p) == ESP_OK) cfg.prot = p;
    if (nvs_get_i32(h, "lang", &p) == ESP_OK) cfg.lang = p;
    else if (!cfg.ssid.empty()) cfg.lang = 0;   // older installation (before the language setting): keep German
    nvs_close(h);
}

static void cfg_save() {
    nvs_handle_t h;
    if (nvs_open("cardlink", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "ssid", cfg.ssid.c_str());
    nvs_set_str(h, "pass", cfg.pass.c_str());
    nvs_set_str(h, "host", cfg.host.c_str());
    nvs_set_str(h, "token", cfg.token.c_str());
    nvs_set_i32(h, "port", cfg.port);
    nvs_set_i32(h, "rot", cfg.rot);
    nvs_set_i32(h, "prot", cfg.prot);
    nvs_set_i32(h, "lang", cfg.lang);
    nvs_commit(h);
    nvs_close(h);
}

static Config cfg_copy() {
    xSemaphoreTake(cfg_mtx, portMAX_DELAY);
    Config c = cfg;
    xSemaphoreGive(cfg_mtx);
    return c;
}

// ---------------------------------------------------------------- State
enum class Net { NoWifi, Connecting, Unreachable, TokenBad, Online };
static volatile bool wifi_up = false;
static volatile Net net_state = Net::NoWifi;
static volatile int frames_count = 0;
static char ip_str[20] = "";
static char peer_name[40] = "";

// image buffer of the Cardputer (RGB565, little endian as sent)
static constexpr int FW = 320, FH = 170;
static uint16_t* fb;
static SemaphoreHandle_t fb_mtx;
static int dirty_top = FH, dirty_bot = -1;

// ---------------------------------------------------------------- Wi-Fi
static void on_wifi(void*, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (!cfg.ssid.empty()) esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_up = false;
        ip_str[0] = 0;
        if (!cfg.ssid.empty()) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_wifi_connect();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        auto* e = (ip_event_got_ip_t*)data;
        snprintf(ip_str, sizeof ip_str, IPSTR, IP2STR(&e->ip_info.ip));
        wifi_up = true;
        ESP_LOGI(TAG, "IP %s", ip_str);
    }
}

static void wifi_apply() {
    wifi_config_t wc = {};
    strncpy((char*)wc.sta.ssid, cfg.ssid.c_str(), sizeof wc.sta.ssid - 1);
    strncpy((char*)wc.sta.password, cfg.pass.c_str(), sizeof wc.sta.password - 1);
    wc.sta.threshold.authmode = cfg.pass.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (!cfg.ssid.empty()) esp_wifi_connect();
}

static bool wifi_init() {
    if (esp_hosted_init() != 0 || esp_hosted_connect_to_slave() != 0) {
        ESP_LOGE(TAG, "ESP32-C6 not responding");
        return false;
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&ic) != ESP_OK) return false;
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi, nullptr);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    wifi_config_t wc = {};
    strncpy((char*)wc.sta.ssid, cfg.ssid.c_str(), sizeof wc.sta.ssid - 1);
    strncpy((char*)wc.sta.password, cfg.pass.c_str(), sizeof wc.sta.password - 1);
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    esp_wifi_start();
    return true;
}

struct ApInfo { std::string ssid; int rssi; bool open; };

static std::vector<ApInfo> wifi_scan() {
    std::vector<ApInfo> out;
    esp_wifi_disconnect();  // otherwise the scan runs next to a connection attempt
    if (esp_wifi_scan_start(nullptr, true) != ESP_OK) return out;
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    std::vector<wifi_ap_record_t> rec(n);
    if (n) esp_wifi_scan_get_ap_records(&n, rec.data());
    for (int i = 0; i < n; i++) {
        std::string s((char*)rec[i].ssid);
        if (s.empty()) continue;
        bool dup = false;
        for (auto& a : out) if (a.ssid == s) { dup = true; break; }
        if (!dup) out.push_back({s, rec[i].rssi, rec[i].authmode == WIFI_AUTH_OPEN});
    }
    if (!cfg.ssid.empty()) esp_wifi_connect();
    return out;
}

// ---------------------------------------------------------------- TCP/HTTP
static int tcp_connect(const Config& c, int timeout_ms) {
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    char ps[8];
    snprintf(ps, sizeof ps, "%d", c.port);
    if (getaddrinfo(c.host.c_str(), ps, &hints, &res) != 0 || !res) return -1;
    int s = socket(res->ai_family, res->ai_socktype, 0);
    if (s >= 0) {
        timeval tv = {timeout_ms / 1000, (timeout_ms % 1000) * 1000};
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        int one = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        if (connect(s, res->ai_addr, res->ai_addrlen) != 0) {
            close(s);
            s = -1;
        }
    }
    freeaddrinfo(res);
    return s;
}

static bool send_all(int s, const void* d, size_t n) {
    auto* p = (const uint8_t*)d;
    while (n) {
        int r = send(s, p, n, 0);
        if (r <= 0) return false;
        p += r;
        n -= r;
    }
    return true;
}

static bool recv_all(int s, void* d, size_t n) {
    auto* p = (uint8_t*)d;
    while (n) {
        int r = recv(s, p, n, 0);
        if (r <= 0) return false;
        p += r;
        n -= r;
    }
    return true;
}

// Reads the status line and headers; returns the status (or -1).
static int read_headers(int s, int* content_len) {
    std::string h;
    char ch;
    while (h.size() < 8192) {
        if (recv(s, &ch, 1, 0) != 1) return -1;
        h += ch;
        if (h.size() >= 4 && h.compare(h.size() - 4, 4, "\r\n\r\n") == 0) break;
    }
    int status = -1;
    if (sscanf(h.c_str(), "HTTP/%*s %d", &status) != 1) return -1;
    if (content_len) {
        *content_len = 0;
        for (size_t i = 0; i < h.size(); i++) h[i] = tolower((unsigned char)h[i]);
        auto p = h.find("content-length:");
        if (p != std::string::npos) *content_len = atoi(h.c_str() + p + 15);
    }
    return status;
}

static std::string json_escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if ((unsigned char)c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += c;
    }
    return o;
}

// ---------------------------------------------------------------- Image stream
static void stream_task(void*) {
    const size_t comp_max = FW * FH * 2 + 4096;
    auto* comp = (uint8_t*)heap_caps_malloc(comp_max, MALLOC_CAP_SPIRAM);
    auto* band = (uint8_t*)heap_caps_malloc(FW * FH * 2, MALLOC_CAP_SPIRAM);
    int backoff = 500;
    for (;;) {
        if (!wifi_up) {
            net_state = cfg.ssid.empty() ? Net::NoWifi : Net::Connecting;
            vTaskDelay(pdMS_TO_TICKS(300));
            continue;
        }
        if (net_state == Net::TokenBad) {  // wait until the token has been changed
            static int bad_gen = -1;
            if (bad_gen == -1) bad_gen = cfg_gen;
            if (bad_gen == cfg_gen) { vTaskDelay(pdMS_TO_TICKS(300)); continue; }
            bad_gen = -1;
        }
        int gen = cfg_gen;
        Config c = cfg_copy();
        int s = tcp_connect(c, 7000);
        if (s < 0) {
            net_state = Net::Unreachable;
            vTaskDelay(pdMS_TO_TICKS(backoff));
            backoff = std::min(5000, backoff * 2);
            continue;
        }
        std::string req = "GET /api/stream?fps=15 HTTP/1.1\r\nHost: " + c.host + "\r\nX-Token: " + c.token +
                          "\r\nConnection: close\r\n\r\n";
        int status = send_all(s, req.data(), req.size()) ? read_headers(s, nullptr) : -1;
        if (status == 401) {
            net_state = Net::TokenBad;
            close(s);
            continue;
        }
        if (status != 200) {
            net_state = Net::Unreachable;
            close(s);
            vTaskDelay(pdMS_TO_TICKS(backoff));
            backoff = std::min(5000, backoff * 2);
            continue;
        }
        net_state = Net::Online;
        backoff = 500;
        // device name for the status bar: fetched again after every reconnect, because
        // another system (e.g. a swapped SD card) may answer on the same address
        {
            char name[sizeof peer_name] = "";
            int s2 = tcp_connect(c, 3000);
            if (s2 >= 0) {
                std::string r2 = "GET /api/info HTTP/1.1\r\nHost: " + c.host + "\r\nX-Token: " + c.token +
                                 "\r\nConnection: close\r\n\r\n";
                int cl = 0;
                if (send_all(s2, r2.data(), r2.size()) && read_headers(s2, &cl) == 200 && cl > 0 && cl < 1024) {
                    std::string body(cl, '\0');
                    if (recv_all(s2, body.data(), cl)) {
                        auto p = body.find("\"name\": \"");
                        if (p != std::string::npos) {
                            auto e = body.find('"', p + 9);
                            snprintf(name, sizeof name, "%s", body.substr(p + 9, e - p - 9).c_str());
                        }
                    }
                }
                close(s2);
            }
            memcpy(peer_name, name, sizeof peer_name);
        }
        uint8_t hdr[12];
        while (gen == cfg_gen && wifi_up) {
            if (!recv_all(s, hdr, 12)) break;
            int y = hdr[0] << 8 | hdr[1], rows = hdr[2] << 8 | hdr[3];
            int w = hdr[4] << 8 | hdr[5], h = hdr[6] << 8 | hdr[7];
            uint32_t len = (uint32_t)hdr[8] << 24 | hdr[9] << 16 | hdr[10] << 8 | hdr[11];
            if (w != FW || h != FH || len > comp_max || y + rows > FH) {
                ESP_LOGW(TAG, "unexpected packet %dx%d len %u", w, h, (unsigned)len);
                break;
            }
            if (len && !recv_all(s, comp, len)) break;
            if (rows == 0) continue;
            size_t want = rows * FW * 2;
            size_t got = tinfl_decompress_mem_to_mem(band, want, comp, len, TINFL_FLAG_PARSE_ZLIB_HEADER);
            if (got != want) {
                ESP_LOGW(TAG, "inflate %u instead of %u", (unsigned)got, (unsigned)want);
                continue;
            }
            xSemaphoreTake(fb_mtx, portMAX_DELAY);
            memcpy(fb + y * FW, band, want);
            dirty_top = std::min(dirty_top, y);
            dirty_bot = std::max(dirty_bot, y + rows - 1);
            xSemaphoreGive(fb_mtx);
            frames_count = frames_count + 1;
        }
        close(s);
        if (net_state == Net::Online) net_state = Net::Unreachable;
        vTaskDelay(pdMS_TO_TICKS(300));
    }
}

// ---------------------------------------------------------------- Sending keys
struct KeyEv {
    int code;     // Linux code, or 0 = character
    int value;    // 1 press, 0 release
    char ch[8];   // character (UTF-8) typed via the server
};
static QueueHandle_t key_q;

static void key_task(void*) {
    int s = -1, gen = -1;
    KeyEv ev;
    for (;;) {
        if (xQueueReceive(key_q, &ev, pdMS_TO_TICKS(20000)) != pdTRUE) {
            if (s >= 0) { close(s); s = -1; }  // close an idle connection
            continue;
        }
        Config c = cfg_copy();
        if (gen != cfg_gen && s >= 0) { close(s); s = -1; }
        gen = cfg_gen;
        char body[96];
        if (ev.code)
            snprintf(body, sizeof body, "{\"code\":%d,\"value\":%d}", ev.code, ev.value);
        else
            snprintf(body, sizeof body, "{\"char\":\"%s\",\"mods\":[]}", json_escape(ev.ch).c_str());
        for (int attempt = 0; attempt < 2; attempt++) {
            if (s < 0) s = tcp_connect(c, 3000);
            if (s < 0) break;
            char req[384];
            int n = snprintf(req, sizeof req,
                             "POST /api/key HTTP/1.1\r\nHost: %s\r\nX-Token: %s\r\nContent-Type: application/json\r\n"
                             "Content-Length: %d\r\n\r\n%s",
                             c.host.c_str(), c.token.c_str(), (int)strlen(body), body);
            int cl = 0;
            int st = send_all(s, req, n) ? read_headers(s, &cl) : -1;
            if (st < 0) { close(s); s = -1; continue; }  // old connection was closed -> try again
            if (cl > 0) {
                std::vector<char> b(cl);
                if (!recv_all(s, b.data(), cl)) { close(s); s = -1; }
            }
            if (st == 401) net_state = Net::TokenBad;
            if (st != 200) ESP_LOGW(TAG, "server answered %d to %s", st, body);
            break;
        }
    }
}

static void send_key(int code, int value) {
    KeyEv e = {code, value, {0}};
    xQueueSend(key_q, &e, pdMS_TO_TICKS(100));
}

static void send_char(const char* ch) {
    KeyEv e = {0, 0, {0}};
    snprintf(e.ch, sizeof e.ch, "%s", ch);
    xQueueSend(key_q, &e, pdMS_TO_TICKS(100));
}

// ---------------------------------------------------------------- Layout
static int SW, SH;           // display size
static int MS = 4;           // scale of the mirror
static int MX, MY;           // position of the mirror
static int BAR_H = 40;       // height of the status bar
static int KB_Y;             // top of the on-screen keyboard (landscape: SH = none)
static bool portrait = false;
static uint16_t* scaled;     // buffer for the scaled band (allocated for 4x)

// ---------------------------------------------------------------- Tab5 Keyboard (I2C 0x6D on G0/G1)
// Registers according to the M5Stack driver: 0x01 status, 0x02 number of events, 0x10 mode (0 = normal),
// 0x11 LED mode (1 = own colours), 0x20 event (bit 7 pressed, bits 4-6 row, 0-3 column),
// 0x60/0x63 colour of LED 1/2. Key = row * 14 + column.
static m5::I2C_Class kb_i2c;
static constexpr uint8_t KB_ADDR = 0x6D;
static constexpr uint32_t KB_FREQ = 400000;
static volatile bool kb_present = false;
static volatile bool kb_checked = false;   // first probe done
struct KbEv { uint8_t id; bool down; };
static QueueHandle_t kb_q;

static bool kb_rd(uint8_t reg, uint8_t* v) { return kb_i2c.readRegister(KB_ADDR, reg, v, 1, KB_FREQ); }
static bool kb_wr(uint8_t reg, uint8_t v) { return kb_i2c.writeRegister(KB_ADDR, reg, &v, 1, KB_FREQ); }

static void kb_leds(uint8_t r, uint8_t g, uint8_t b) {
    uint8_t c[3] = {r, g, b};
    kb_i2c.writeRegister(KB_ADDR, 0x60, c, 3, KB_FREQ);
    kb_i2c.writeRegister(KB_ADDR, 0x63, c, 3, KB_FREQ);
}

static void kb_task(void*) {
    kb_i2c.begin(I2C_NUM_0, GPIO_NUM_0, GPIO_NUM_1);
    int errs = 0, led = -1;
    for (;;) {
        if (!kb_present) {
            uint8_t v;
            if (kb_rd(0x00, &v)) {
                uint8_t ver = 0;
                kb_rd(0xFE, &ver);
                kb_wr(0x10, 0);   // normal mode: press/release with row/column
                kb_wr(0x02, 0);   // clear the queue
                kb_wr(0x01, 0);
                kb_wr(0x11, 1);   // control the LEDs ourselves
                kb_present = true;
                led = -1;
                errs = 0;
                ESP_LOGI(TAG, "Tab5 Keyboard found, firmware %d", ver);
                kb_checked = true;
            } else {
                kb_checked = true;
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
        }
        uint8_t n = 0;
        if (!kb_rd(0x02, &n)) {
            if (++errs > 20) {
                kb_present = false;
                ESP_LOGW(TAG, "Tab5 Keyboard disconnected");
            }
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        errs = 0;
        if (n) {
            for (int i = 0; i < n && i < 32; i++) {
                uint8_t e;
                if (!kb_rd(0x20, &e) || e == 0xFF) continue;
                int row = (e >> 4) & 7, col = e & 15;
                if (row < 5 && col < 14) {
                    KbEv k = {(uint8_t)(row * 14 + col), (e & 0x80) != 0};
                    xQueueSend(kb_q, &k, 0);
                }
            }
            kb_wr(0x01, 0);
        }
        // LEDs show the connection state: green connected, yellow connecting, red error, blue no Wi-Fi
        int want = (int)net_state;
        if (want != led) {
            led = want;
            switch (net_state) {
                case Net::Online: kb_leds(0, 40, 0); break;
                case Net::Connecting: kb_leds(40, 30, 0); break;
                case Net::NoWifi: kb_leds(0, 0, 40); break;
                default: kb_leds(50, 0, 0); break;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// Layout of the 70 keys (same order as the M5Stack example, row * 14 + column)
enum { KID_ESC = 0, KID_DEL = 13, KID_TAB = 28, KID_BS = 41, KID_SYM = 42, KID_AA = 43, KID_UP = 53, KID_ENT = 55,
       KID_CTRL = 56, KID_ALT = 57, KID_LT = 66, KID_DN = 67, KID_RT = 68, KID_SPC = 69 };

struct KMap {
    int code;          // Linux code (0 = type the character via the server)
    const char* ch;    // character
    const char* chs;   // character with Aa (shift)
    const char* sym;   // character with Sym
    int symcode;       // Linux code with Sym (e.g. F keys, page up/down)
};
static const KMap kmap[70] = {
    // row 0: Esc 1-0 - + Del   (Sym + digit = F1-F10)
    {1, nullptr, nullptr, nullptr, 0}, {2, "1", "!", nullptr, 59}, {3, "2", "@", nullptr, 60}, {4, "3", "#", nullptr, 61},
    {5, "4", "$", nullptr, 62}, {6, "5", "%", nullptr, 63}, {7, "6", "^", nullptr, 64}, {8, "7", "&", nullptr, 65},
    {9, "8", "*", nullptr, 66}, {10, "9", "(", nullptr, 67}, {11, "0", ")", nullptr, 68},
    {0, "-", "_", nullptr, 87}, {0, "+", "+", nullptr, 88}, {111, nullptr, nullptr, nullptr, 0},
    // row 1: ` ! @ # $ % ^ & * ( ) [ ] \   (Sym layer as printed on the keys)
    {0, "`", "~", "~", 0}, {0, "!", "!", "?", 0}, {0, "@", "@", nullptr, 0}, {0, "#", "#", nullptr, 0},
    {0, "$", "$", nullptr, 0}, {0, "%", "%", nullptr, 0}, {0, "^", "^", nullptr, 0}, {0, "&", "&", nullptr, 0},
    {0, "*", "*", "/", 0}, {0, "(", "(", "<", 0}, {0, ")", ")", ">", 0}, {0, "[", "[", "{", 0},
    {0, "]", "]", "}", 0}, {0, "\\", "\\", "|", 0},
    // row 2: Tab q-p ; ' BS
    {15, nullptr, nullptr, nullptr, 0}, {16, "q", "Q", nullptr, 0}, {17, "w", "W", nullptr, 0}, {18, "e", "E", nullptr, 0},
    {19, "r", "R", nullptr, 0}, {20, "t", "T", nullptr, 0}, {21, "y", "Y", nullptr, 0}, {22, "u", "U", nullptr, 0},
    {23, "i", "I", nullptr, 0}, {24, "o", "O", nullptr, 0}, {25, "p", "P", nullptr, 0},
    {0, ";", ":", ":", 0}, {0, "'", "\"", "\"", 0}, {14, nullptr, nullptr, nullptr, 111},
    // row 3: Sym Aa a-l Up _ Enter
    {0, nullptr, nullptr, nullptr, 0}, {42, nullptr, nullptr, nullptr, 0}, {30, "a", "A", nullptr, 0}, {31, "s", "S", nullptr, 0},
    {32, "d", "D", nullptr, 0}, {33, "f", "F", nullptr, 0}, {34, "g", "G", nullptr, 0}, {35, "h", "H", nullptr, 0},
    {36, "j", "J", nullptr, 0}, {37, "k", "K", nullptr, 0}, {38, "l", "L", nullptr, 0},
    {103, nullptr, nullptr, nullptr, 104}, {0, "_", "_", "=", 0}, {28, nullptr, nullptr, nullptr, 0},
    // row 4: Ctrl Alt z-m . Left Down Right Space
    {29, nullptr, nullptr, nullptr, 0}, {56, nullptr, nullptr, nullptr, 0}, {44, "z", "Z", nullptr, 0}, {45, "x", "X", nullptr, 0},
    {46, "c", "C", nullptr, 0}, {47, "v", "V", nullptr, 0}, {48, "b", "B", nullptr, 0}, {49, "n", "N", nullptr, 0},
    {50, "m", "M", nullptr, 0}, {0, ".", ".", ",", 0},
    {105, nullptr, nullptr, nullptr, 102}, {108, nullptr, nullptr, nullptr, 109}, {106, nullptr, nullptr, nullptr, 107},
    {57, " ", " ", nullptr, 0},
};

// Modifiers: held they act together with other keys, tapped they latch for the next key.
struct Mod {
    const char* name;
    int code;   // 0 = local only (Sym)
    bool held, used, sticky, was_sticky;
};
static Mod m_shift = {"Aa", 42, false, false, false, false};
static Mod m_ctrl = {"Strg", 29, false, false, false, false};
static Mod m_alt = {"Alt", 56, false, false, false, false};
static Mod m_sym = {"Sym", 0, false, false, false, false};
static Mod* mods[] = {&m_shift, &m_ctrl, &m_alt, &m_sym};

static Mod* mod_for(int id) {
    switch (id) {
        case KID_AA: return &m_shift;
        case KID_CTRL: return &m_ctrl;
        case KID_ALT: return &m_alt;
        case KID_SYM: return &m_sym;
    }
    return nullptr;
}
static bool active(const Mod& m) { return m.held || m.sticky; }

// What was sent to the Cardputer on press, so the release matches
struct DownInfo { int code; int extra[3]; int n_extra; };
static DownInfo down_info[70];

// ---------------------------------------------------------------- User interface
enum class Screen { Main, Menu, WifiList, Edit };
static Screen screen = Screen::Main;
static std::vector<ApInfo> aps;
static int sel = 0;
static int edit_field = 1;
static std::string ed_val[5];  // Wi-Fi, password, address, port, token
static const char* ed_label(int i) {
    switch (i) {
        case 0: return T("WLAN", "Wi-Fi");
        case 1: return T("Passwort", "Password");
        case 2: return T("Adresse", "Address");
        case 3: return "Port";
        default: return "Token";
    }
}
static const char* menu_item(int i) {
    switch (i) {
        case 0: return T("WLAN w\xC3\xA4hlen", "Choose Wi-Fi");
        case 1: return T("Verbindung (Adresse, Port, Token)", "Connection (address, port, token)");
        case 2: return T("Bild um 180\xC2\xB0 drehen", "Rotate screen 180\xC2\xB0");
        case 3: return T("Sprache: Deutsch  \xE2\x86\x92  English", "Language: English  \xE2\x86\x92  Deutsch");
        default: return T("Zur\xC3\xBC" "ck", "Back");
    }
}
static constexpr int MENU_N = 5;
static std::string last_status;
static Net last_net = Net::NoWifi;
static bool last_blank = false;

// ---------------------------------------------------------------- On-screen keyboard (portrait without Tab5 Keyboard)
enum OKind { O_CODE, O_CHAR, O_SHIFT, O_CTRL, O_ALT, O_SYM };
struct OKeyDef {
    const char* label;
    OKind kind;
    int code;          // Linux code (O_CODE)
    const char* ch;    // character without shift (for text / O_CHAR)
    const char* chs;   // character with shift
    float w;           // relative width
};
struct OKey { OKeyDef d; int x, y, w, h; bool down; };
static std::vector<OKey> okeys;
static bool o_sym = false, o_shift = false, o_ctrl = false, o_alt = false;

#define OC(l, c, a, b) {l, O_CODE, c, a, b, 1}
#define OS(l) {l, O_CHAR, 0, l, l, 1}

static std::vector<std::vector<OKeyDef>> osk_rows() {
    std::vector<std::vector<OKeyDef>> r;
    r.push_back({OC("Esc", 1, nullptr, nullptr), OC("Tab", 15, nullptr, nullptr), {T("Strg", "Ctrl"), O_CTRL, 29, nullptr, nullptr, 1},
                 {"Alt", O_ALT, 56, nullptr, nullptr, 1}, OC(T("Entf", "Del"), 111, nullptr, nullptr), OC("<BS>", 14, nullptr, nullptr)});
    if (!o_sym) {
        r.push_back({OC("1", 2, "1", "!"), OC("2", 3, "2", "@"), OC("3", 4, "3", "#"), OC("4", 5, "4", "$"),
                     OC("5", 6, "5", "%"), OC("6", 7, "6", "^"), OC("7", 8, "7", "&"), OC("8", 9, "8", "*"),
                     OC("9", 10, "9", "("), OC("0", 11, "0", ")")});
        r.push_back({OC("q", 16, "q", "Q"), OC("w", 17, "w", "W"), OC("e", 18, "e", "E"), OC("r", 19, "r", "R"),
                     OC("t", 20, "t", "T"), OC("y", 21, "y", "Y"), OC("u", 22, "u", "U"), OC("i", 23, "i", "I"),
                     OC("o", 24, "o", "O"), OC("p", 25, "p", "P")});
        r.push_back({OC("a", 30, "a", "A"), OC("s", 31, "s", "S"), OC("d", 32, "d", "D"), OC("f", 33, "f", "F"),
                     OC("g", 34, "g", "G"), OC("h", 35, "h", "H"), OC("j", 36, "j", "J"), OC("k", 37, "k", "K"),
                     OC("l", 38, "l", "L"), OS("'")});
        r.push_back({{"Shift", O_SHIFT, 42, nullptr, nullptr, 1.5f}, OC("z", 44, "z", "Z"), OC("x", 45, "x", "X"),
                     OC("c", 46, "c", "C"), OC("v", 47, "v", "V"), OC("b", 48, "b", "B"), OC("n", 49, "n", "N"),
                     OC("m", 50, "m", "M"), OS(","), OS(".")});
    } else {
        r.push_back({OS("!"), OS("@"), OS("#"), OS("$"), OS("%"), OS("^"), OS("&"), OS("*"), OS("("), OS(")")});
        r.push_back({OS("`"), OS("~"), OS("_"), OS("="), OS("+"), OS("["), OS("]"), OS("{"), OS("}"), OS("|")});
        r.push_back({OS("\\"), OS(";"), OS(":"), OS("\""), OS("<"), OS(">"), OS("?"), OS("/"), OS("-"), OS("'")});
        r.push_back({{"Shift", O_SHIFT, 42, nullptr, nullptr, 1.5f}, OC("F1", 59, nullptr, nullptr), OC("F2", 60, nullptr, nullptr),
                     OC("F3", 61, nullptr, nullptr), OC("F4", 62, nullptr, nullptr), OC("F5", 63, nullptr, nullptr),
                     OC("Bild^", 104, nullptr, nullptr), OC("Bildv", 109, nullptr, nullptr), OS(","), OS(".")});
    }
    r.push_back({{o_sym ? "abc" : "Sym", O_SYM, 0, nullptr, nullptr, 1.5f}, OS("-"), OS("/"),
                 {T("Leertaste", "Space"), O_CODE, 57, " ", " ", 4.0f}, {"Enter", O_CODE, 28, nullptr, nullptr, 2.0f}});
    r.push_back({OC("<", 105, nullptr, nullptr), OC("^", 103, nullptr, nullptr), OC("v", 108, nullptr, nullptr),
                 OC(">", 106, nullptr, nullptr), OC(T("Pos1", "Home"), 102, nullptr, nullptr), OC(T("Ende", "End"), 107, nullptr, nullptr)});
    return r;
}

static void osk_build() {
    okeys.clear();
    auto rows = osk_rows();
    const int gap = 6, margin = 6;
    int rh = (SH - KB_Y - margin) / (int)rows.size();
    for (size_t ri = 0; ri < rows.size(); ri++) {
        float units = 0;
        for (auto& d : rows[ri]) units += d.w;
        float uw = (SW - 2 * margin - gap * (rows[ri].size() - 1)) / units;
        float x = margin;
        for (auto& d : rows[ri]) {
            int w = (int)(d.w * uw + 0.5f);
            okeys.push_back({d, (int)x, KB_Y + (int)ri * rh, w, rh - gap, false});
            x += d.w * uw + gap;
        }
    }
}

static bool osk_latched(const OKey& k) {
    return (k.d.kind == O_SHIFT && o_shift) || (k.d.kind == O_CTRL && o_ctrl) || (k.d.kind == O_ALT && o_alt) ||
           (k.d.kind == O_SYM && o_sym);
}

static void arrow(int cx, int cy, int dir, uint32_t col) {  // 0 left, 1 up, 2 down, 3 right
    auto& d = M5.Display;
    const int a = 16;
    switch (dir) {
        case 0: d.fillTriangle(cx - a, cy, cx + a / 2, cy - a, cx + a / 2, cy + a, col); break;
        case 1: d.fillTriangle(cx, cy - a, cx - a, cy + a / 2, cx + a, cy + a / 2, col); break;
        case 2: d.fillTriangle(cx, cy + a, cx - a, cy - a / 2, cx + a, cy - a / 2, col); break;
        case 3: d.fillTriangle(cx + a, cy, cx - a / 2, cy - a, cx - a / 2, cy + a, col); break;
    }
}

static void osk_draw_key(const OKey& k) {
    auto& d = M5.Display;
    bool hi = k.down || osk_latched(k);
    uint32_t bg = hi ? C_ACC : C_PANEL, fg = hi ? C_BG : C_FG;
    d.fillRoundRect(k.x, k.y, k.w, k.h, 10, bg);
    if (!hi) d.drawRoundRect(k.x, k.y, k.w, k.h, 10, C_LINE);
    int cx = k.x + k.w / 2, cy = k.y + k.h / 2;
    const char* l = k.d.label;
    if (k.d.kind == O_CODE && k.d.code >= 103 && k.d.code <= 108 && strlen(l) == 1) {
        arrow(cx, cy, k.d.code == 105 ? 0 : k.d.code == 103 ? 1 : k.d.code == 108 ? 2 : 3, fg);
        return;
    }
    if (!strcmp(l, "<BS>")) {  // backspace drawn as a symbol
        int w = 44, h = 30, x = cx - w / 2 + 6, y = cy - h / 2;
        d.fillTriangle(x - 14, cy, x, y, x, y + h, fg);
        d.fillRect(x, y, w - 6, h, fg);
        d.drawLine(x + 8, y + 7, x + 24, y + h - 7, bg);
        d.drawLine(x + 9, y + 7, x + 25, y + h - 7, bg);
        d.drawLine(x + 24, y + 7, x + 8, y + h - 7, bg);
        d.drawLine(x + 25, y + 7, x + 9, y + h - 7, bg);
        return;
    }
    std::string text = l;
    if (!strcmp(l, "Bild^")) text = T("Bild\xE2\x86\x91", "PgUp");
    else if (!strcmp(l, "Bildv")) text = T("Bild\xE2\x86\x93", "PgDn");
    else if (k.d.kind == O_CODE && o_shift && k.d.chs && strlen(l) == 1) text = k.d.chs;
    d.setTextColor(fg, bg);
    d.setFont(text.size() <= 2 ? &fonts::lgfxJapanGothicP_40 : &fonts::lgfxJapanGothicP_28);
    d.setTextDatum(middle_center);
    d.drawString(text.c_str(), cx, cy);
}

static void osk_draw_keys() {
    if (!portrait) return;
    M5.Display.fillRect(0, KB_Y - 4, SW, SH - KB_Y + 4, C_BG);
    for (auto& k : okeys) osk_draw_key(k);
}

// ---------------------------------------------------------------- Orientation (portrait/landscape)
static void apply_layout(bool p) {
    portrait = p;
    int r = p ? cfg.prot : cfg.rot;
    M5.Display.setRotation(r);
    bool is_p = M5.Display.width() < M5.Display.height();
    if (is_p != p) {   // stored rotation does not match the orientation -> turn by 90°
        r = (r + 1) & 3;
        M5.Display.setRotation(r);
        (p ? cfg.prot : cfg.rot) = r;
    }
    SW = M5.Display.width();
    SH = M5.Display.height();
    BAR_H = p ? 52 : 40;
    if (p) {
        MS = std::max(1, std::min((SW - 16) / FW, 3));
        MX = (SW - FW * MS) / 2;
        MY = BAR_H + 14;
        KB_Y = MY + FH * MS + 18;
        o_sym = o_shift = o_ctrl = o_alt = false;
        osk_build();
    } else {
        MS = std::max(1, std::min(SW / FW, (SH - BAR_H) / FH));
        MX = (SW - FW * MS) / 2;
        MY = BAR_H + (SH - BAR_H - FH * MS) / 2;
        KB_Y = SH;
        okeys.clear();
    }
    ESP_LOGI(TAG, "%s, display %dx%d (rotation %d), mirror x%d", p ? "portrait" : "landscape", SW, SH, r, MS);
}

// ---------------------------------------------------------------- Battery of the Tab5
// Two Li-ion cells in series, measured by the INA226. The level is estimated from the voltage,
// corrected by the voltage drop across the internal resistance (otherwise it jumps on plugging in).
static int batt_pct = -1;          // shown level, -1 = no battery / no reading
static bool batt_charging = false;
static constexpr int BATT_LOW = 15;
static bool batt_low() { return batt_pct >= 0 && batt_pct <= BATT_LOW && !batt_charging; }

static int batt_level(float cell_mv) {
    static constexpr struct { int mv, pct; } curve[] = {{4120, 100}, {4000, 88}, {3900, 77}, {3800, 62}, {3700, 43},
                                                        {3600, 25}, {3500, 12}, {3400, 5}, {3300, 0}};
    if (cell_mv >= curve[0].mv) return 100;
    for (size_t i = 1; i < sizeof curve / sizeof curve[0]; i++) {
        auto &hi = curve[i - 1], &lo = curve[i];
        if (cell_mv >= lo.mv) return lo.pct + (int)((cell_mv - lo.mv) * (hi.pct - lo.pct) / (hi.mv - lo.mv) + 0.5f);
    }
    return 0;
}

static void batt_poll() {   // every 2 s, main task only (internal I2C bus)
    static constexpr float PACK_OHM = 0.15f;
    static float avg = 0;
    static int polls = 0;
    int mv = M5.Power.getBatteryVoltage();
    int ma = M5.Power.getBatteryCurrent();   // + charging, - discharging
    if (mv < 5000 || mv > 9000) {
        batt_pct = -1;
        batt_charging = false;
        avg = 0;
        return;
    }
    float cell = (mv - ma * PACK_OHM) / 2;
    avg = avg > 0 ? avg + (cell - avg) / 8 : cell;
    bool chg = ma > (batt_charging ? 30 : 60);
    int pct = batt_level(avg);
    // show a new value only from 2 % on, so that the display does not flicker between two numbers
    if (batt_pct < 0 || chg != batt_charging || abs(pct - batt_pct) >= 2 || pct == 0 || pct == 100) batt_pct = pct;
    batt_charging = chg;
    if (polls++ % 30 == 0) ESP_LOGI(TAG, "battery %d mV, %d mA -> %d %%%s", mv, ma, batt_pct, chg ? ", charging" : "");
}

// draws the battery right-aligned at xr in the status bar, returns its left edge
static int draw_batt(int xr) {
    if (batt_pct < 0) return xr;
    auto& d = M5.Display;
    char txt[16];
    snprintf(txt, sizeof txt, "%d%%", batt_pct);
    uint32_t col = batt_charging ? C_OK : batt_low() ? C_BAD : batt_pct <= 30 ? C_ACC : C_FG;
    int bw = portrait ? 44 : 38, bh = portrait ? 24 : 20, y = (BAR_H - bh) / 2;
    d.setTextDatum(middle_right);
    d.setTextColor(col, C_PANEL);
    d.drawString(txt, xr, BAR_H / 2);
    int x = xr - d.textWidth("100%") - 12 - bw;   // fixed place, independent of the number of digits
    d.drawRoundRect(x, y, bw, bh, 4, col);
    d.drawRoundRect(x + 1, y + 1, bw - 2, bh - 2, 3, col);
    d.fillRect(x + bw, y + bh / 2 - 4, 4, 8, col);
    int fill = (bw - 8) * batt_pct / 100;
    if (batt_pct > 0) d.fillRect(x + 4, y + 4, std::max(fill, 2), bh - 8, col);
    if (batt_charging) {   // lightning bolt with a dark edge
        int cx = x + bw / 2, cy = BAR_H / 2, h = bh / 2 + 2;
        auto bolt = [&](int g, uint32_t c) {
            d.fillTriangle(cx + 3 + g, cy - h - g, cx - 7 - g, cy + 2 + g, cx + 2 + g, cy + 2 + g, c);
            d.fillTriangle(cx - 3 - g, cy + h + g, cx + 7 + g, cy - 2 - g, cx - 2 - g, cy - 2 - g, c);
        };
        bolt(2, C_PANEL);
        bolt(0, C_ACC);
    }
    return x;
}

// ---------------------------------------------------------------- Drawing
static void draw_bar(bool force) {
    char buf[96];
    const char* st;
    switch (net_state) {
        case Net::NoWifi: st = T("kein WLAN eingerichtet", "no Wi-Fi set up"); break;
        case Net::Connecting: st = T("verbinde WLAN \xE2\x80\xA6", "connecting Wi-Fi \xE2\x80\xA6"); break;
        case Net::Unreachable: st = T("Cardputer nicht erreichbar", "Cardputer not reachable"); break;
        case Net::TokenBad: st = T("Token falsch", "wrong token"); break;
        default: st = nullptr;
    }
    static int fps = 0;
    static uint32_t last = 0;
    uint32_t now = lgfx::millis();
    if (now - last >= 1000) { fps = frames_count; frames_count = 0; last = now; }
    if (st) snprintf(buf, sizeof buf, "%s", st);
    else snprintf(buf, sizeof buf, T("%s  \xC2\xB7  %d Bilder/s", "%s  \xC2\xB7  %d fps"), peer_name[0] ? peer_name : T("verbunden", "connected"), fps);
    std::string modtxt;
    if (!portrait) for (auto* m : mods) if (active(*m)) { modtxt += m == &m_ctrl ? T("Strg", "Ctrl") : m->name; modtxt += ' '; }
    std::string key = std::string(buf) + "|" + modtxt + (portrait ? "p" : "q") + std::to_string(batt_pct) + (batt_charging ? "+" : "");
    if (!force && key == last_status) return;
    last_status = key;
    auto& d = M5.Display;
    d.fillRect(0, 0, SW, BAR_H, C_PANEL);
    d.setFont(portrait ? &fonts::lgfxJapanGothicP_28 : &fonts::lgfxJapanGothicP_24);
    // right side first: what remains is for the status text
    int xr = draw_batt(portrait ? SW - 124 : SW - 12) - (batt_pct >= 0 ? 20 : 0);
    if (portrait) {   // menu button
        d.fillRoundRect(SW - 110, 6, 100, BAR_H - 12, 8, C_LINE);
        d.setTextColor(C_FG, C_LINE);
        d.setTextDatum(middle_center);
        d.drawString(T("Men\xC3\xBC", "Menu"), SW - 60, BAR_H / 2);
    } else {
        const char* hint = batt_low() ? T("Akku schwach \xE2\x80\x93 bitte laden", "Battery low \xE2\x80\x93 please charge")
                                      : T("Sym+Esc: Men\xC3\xBC", "Sym+Esc: menu");
        d.setTextDatum(middle_right);
        d.setTextColor(batt_low() ? C_BAD : C_DIM, C_PANEL);
        d.drawString(hint, xr, BAR_H / 2);
        xr -= d.textWidth(hint) + 16;
        if (!modtxt.empty()) {
            int mw = d.textWidth(modtxt.c_str()) + 16;
            d.fillRoundRect(xr - mw, 6, mw, BAR_H - 12, 6, C_ACC);
            d.setTextColor(C_BG, C_ACC);
            d.setTextDatum(middle_center);
            d.drawString(modtxt.c_str(), xr - mw / 2, BAR_H / 2);
            xr -= mw + 12;
        }
    }
    // portrait is narrow: leave out the title if the status text would not fit beside it
    int x0 = portrait ? 140 : 120;
    bool title = x0 + 28 + d.textWidth(buf) + (st || fps > 9 ? 0 : d.textWidth("0")) <= xr;
    d.setTextDatum(middle_left);
    d.setTextColor(C_FG, C_PANEL);
    if (title) d.drawString("CardLink", 12, BAR_H / 2);
    else x0 = 12;
    d.setClipRect(0, 0, std::max(xr, 1), BAR_H);
    d.setTextColor(net_state == Net::Online ? C_OK : C_BAD, C_PANEL);
    d.drawString("\xE2\x97\x8F", x0, BAR_H / 2);
    d.setTextColor(C_DIM, C_PANEL);
    d.drawString(buf, x0 + 28, BAR_H / 2);
    d.clearClipRect();
}

static void draw_mirror_frame() {
    auto& d = M5.Display;
    d.fillRect(0, BAR_H, SW, KB_Y - BAR_H - (portrait ? 4 : 0), C_BG);
    if (portrait) d.drawRect(MX - 2, MY - 2, FW * MS + 4, FH * MS + 4, C_LINE);
    xSemaphoreTake(fb_mtx, portMAX_DELAY);
    dirty_top = 0;
    dirty_bot = FH - 1;
    xSemaphoreGive(fb_mtx);
}

static void overlay(const char* msg) {
    auto& d = M5.Display;
    d.setFont(portrait ? &fonts::lgfxJapanGothicP_28 : &fonts::lgfxJapanGothicP_36);
    int w = std::min((int)d.textWidth(msg) + 40, FW * MS - 8);
    int h = portrait ? 56 : 80;
    int x = MX + (FW * MS - w) / 2, y = MY + (FH * MS - h) / 2;
    d.fillRoundRect(x, y, w, h, 12, C_PANEL);
    d.setTextColor(C_FG, C_PANEL);
    d.setTextDatum(middle_center);
    d.drawString(msg, x + w / 2, y + h / 2);
}

static bool fb_blank() {
    for (int i = 0; i < FW * FH; i += 37)
        if (fb[i]) return false;
    return true;
}

static void draw_mirror() {
    int top, bot;
    xSemaphoreTake(fb_mtx, portMAX_DELAY);
    top = dirty_top;
    bot = dirty_bot;
    dirty_top = FH;
    dirty_bot = -1;
    if (bot >= top) {
        int sw = FW * MS;
        for (int y = top; y <= bot; y++) {
            uint16_t* src = fb + y * FW;
            uint16_t* dst = scaled + (y - top) * MS * sw;
            for (int x = 0; x < FW; x++) {
                uint16_t v = src[x];
                for (int k = 0; k < MS; k++) dst[x * MS + k] = v;
            }
            for (int k = 1; k < MS; k++) memcpy(dst + k * sw, dst, sw * 2);
        }
    }
    bool blank = bot >= top ? fb_blank() : last_blank;
    xSemaphoreGive(fb_mtx);
    if (bot >= top) M5.Display.pushImage(MX, MY + top * MS, FW * MS, (bot - top + 1) * MS, (const lgfx::rgb565_t*)scaled);
    Net n = net_state;
    if (n != Net::Online) {
        if (n != last_net || bot >= top) {
            const char* m = n == Net::NoWifi ? (portrait ? T("\"Men\xC3\xBC\" \xE2\x86\x92 WLAN einrichten", "\"Menu\" \xE2\x86\x92 set up Wi-Fi")
                                                         : T("Sym+Esc \xE2\x86\x92 WLAN einrichten", "Sym+Esc \xE2\x86\x92 set up Wi-Fi")) :
                            n == Net::Connecting ? T("Verbinde mit dem WLAN \xE2\x80\xA6", "Connecting to Wi-Fi \xE2\x80\xA6") :
                            n == Net::TokenBad ? T("Token falsch \xE2\x80\x93 im Men\xC3\xBC \xC3\xA4ndern", "Wrong token \xE2\x80\x93 change it in the menu")
                                               : T("Cardputer nicht erreichbar", "Cardputer not reachable");
            overlay(m);
        }
    } else if (blank && (bot >= top || !last_blank)) {
        overlay(portrait ? T("Display aus \xE2\x80\x93 Tab weckt es", "Display off \xE2\x80\x93 Tab wakes it")
                         : T("Display aus \xE2\x80\x93 eine Taste (z. B. Tab) weckt es", "Display off \xE2\x80\x93 any key (e.g. Tab) wakes it"));
    }
    if ((n != last_net && n == Net::Online) || (last_blank && !blank)) draw_mirror_frame();
    last_net = n;
    last_blank = blank;
}

static void draw_main() {
    M5.Display.fillScreen(C_BG);
    draw_bar(true);
    draw_mirror_frame();
    last_net = Net::NoWifi;
    osk_draw_keys();
}

// list with selection (menu and Wi-Fi list)
static constexpr int ROW_Y0 = 110, ROW_PITCH = 72;
static void draw_list(const char* title, const std::vector<std::string>& rows, const std::vector<std::string>& right,
                      const char* hint) {
    auto& d = M5.Display;
    d.fillScreen(C_BG);
    d.setFont(&fonts::lgfxJapanGothicP_40);
    d.setTextDatum(top_left);
    d.setTextColor(C_FG, C_BG);
    d.drawString(title, 40, 36);
    d.setFont(&fonts::lgfxJapanGothicP_32);
    int maxrows = (SH - ROW_Y0 - 70) / ROW_PITCH;
    int first = sel >= maxrows ? sel - maxrows + 1 : 0;
    for (int i = first; i < (int)rows.size() && i < first + maxrows; i++) {
        int y = ROW_Y0 + (i - first) * ROW_PITCH;
        bool on = i == sel;
        uint32_t bg = on ? C_ACC : C_PANEL, fg = on ? C_BG : C_FG;
        d.fillRoundRect(40, y, SW - 80, ROW_PITCH - 8, 10, bg);
        d.setTextColor(fg, bg);
        d.setTextDatum(middle_left);
        d.drawString(rows[i].c_str(), 64, y + (ROW_PITCH - 8) / 2);
        if (i < (int)right.size() && !right[i].empty()) {
            d.setTextDatum(middle_right);
            d.setTextColor(on ? C_BG : C_DIM, bg);
            d.drawString(right[i].c_str(), SW - 64, y + (ROW_PITCH - 8) / 2);
        }
    }
    d.setFont(&fonts::lgfxJapanGothicP_24);
    d.setTextColor(C_DIM, C_BG);
    d.setTextDatum(bottom_left);
    d.drawString(portrait ? T("Zum Ausw\xC3\xA4hlen antippen", "Tap to select") : hint, 40, SH - 24);
}

static void draw_menu() {
    std::vector<std::string> rows;
    for (int i = 0; i < MENU_N; i++) rows.push_back(menu_item(i));
    std::vector<std::string> right = {cfg.ssid.empty() ? T("nicht eingerichtet", "not set up") : cfg.ssid,
                                      portrait ? "" : cfg.host + ":" + std::to_string(cfg.port), "", "", ""};
    char title[64];
    snprintf(title, sizeof title, "CardLink %s", VERSION);
    draw_list(title, rows, right, T("\xE2\x86\x91\xE2\x86\x93 ausw\xC3\xA4hlen   Enter \xC3\xB6" "ffnen   Esc zur\xC3\xBC" "ck",
                                    "\xE2\x86\x91\xE2\x86\x93 select   Enter open   Esc back"));
}

// Wi-Fi list: networks, then "Scan again" and "Back"
static int wifi_rows() { return (int)aps.size() + 2; }

static void draw_wifi_list(bool scanning) {
    if (scanning) {
        draw_list(T("WLAN w\xC3\xA4hlen", "Choose Wi-Fi"), {T("Suche Netze \xE2\x80\xA6", "Scanning \xE2\x80\xA6")}, {}, "");
        return;
    }
    std::vector<std::string> rows, right;
    for (auto& a : aps) {
        rows.push_back(a.ssid);
        right.push_back(std::string(a.open ? T("offen  ", "open  ") : "") + std::to_string(a.rssi) + " dBm");
    }
    rows.push_back(aps.empty() ? T("Keine Netze gefunden \xE2\x80\x93 neu suchen", "No networks found \xE2\x80\x93 scan again") : T("Neu suchen", "Scan again"));
    right.push_back("");
    rows.push_back(T("Zur\xC3\xBC" "ck", "Back"));
    draw_list(T("WLAN w\xC3\xA4hlen", "Choose Wi-Fi"), rows, right,
              T("\xE2\x86\x91\xE2\x86\x93 ausw\xC3\xA4hlen   Enter weiter   Tab neu suchen   Esc zur\xC3\xBC" "ck",
                "\xE2\x86\x91\xE2\x86\x93 select   Enter next   Tab scan again   Esc back"));
}

// input form: full screen in landscape, above the on-screen keyboard in portrait
static int ed_y(int i) { return portrait ? BAR_H + 12 + i * 58 : ROW_Y0 + i * 88; }
static int ed_h() { return portrait ? 50 : 72; }
static int ed_btn_y() { return ed_y(5) + 6; }

static void draw_edit() {
    auto& d = M5.Display;
    if (portrait) {
        d.fillRect(0, 0, SW, KB_Y - 4, C_BG);
        d.fillRect(0, 0, SW, BAR_H, C_PANEL);
        d.setFont(&fonts::lgfxJapanGothicP_28);
        d.setTextDatum(middle_left);
        d.setTextColor(C_FG, C_PANEL);
        d.drawString(T("Verbindung", "Connection"), 14, BAR_H / 2);
    } else {
        d.fillScreen(C_BG);
        d.setFont(&fonts::lgfxJapanGothicP_40);
        d.setTextDatum(top_left);
        d.setTextColor(C_FG, C_BG);
        d.drawString(T("Verbindung", "Connection"), 40, 36);
    }
    d.setFont(portrait ? &fonts::lgfxJapanGothicP_28 : &fonts::lgfxJapanGothicP_32);
    int lx = portrait ? 16 : 40, fx = portrait ? 160 : 260;
    for (int i = 0; i < 5; i++) {
        int y = ed_y(i), h = ed_h();
        bool on = i == edit_field;
        d.setTextColor(C_DIM, C_BG);
        d.setTextDatum(middle_left);
        d.drawString(ed_label(i), lx, y + h / 2);
        d.fillRoundRect(fx, y, SW - fx - lx, h, 10, C_PANEL);
        d.drawRoundRect(fx, y, SW - fx - lx, h, 10, on ? C_ACC : C_LINE);
        if (on) d.drawRoundRect(fx + 1, y + 1, SW - fx - lx - 2, h - 2, 9, C_ACC);
        std::string v = ed_val[i] + (on ? "_" : "");
        d.setTextColor(C_FG, C_PANEL);
        d.drawString(v.c_str(), fx + 20, y + h / 2);
    }
    if (portrait) {
        int by = ed_btn_y(), bh = KB_Y - 14 - by;
        d.fillRoundRect(16, by, SW / 2 - 24, bh, 10, C_ACC);
        d.fillRoundRect(SW / 2 + 8, by, SW / 2 - 24, bh, 10, C_LINE);
        d.setTextDatum(middle_center);
        d.setTextColor(C_BG, C_ACC);
        d.drawString(T("Speichern", "Save"), 16 + (SW / 2 - 24) / 2, by + bh / 2);
        d.setTextColor(C_FG, C_LINE);
        d.drawString(T("Abbrechen", "Cancel"), SW / 2 + 8 + (SW / 2 - 24) / 2, by + bh / 2);
    } else {
        d.setFont(&fonts::lgfxJapanGothicP_24);
        d.setTextColor(C_DIM, C_BG);
        d.setTextDatum(bottom_left);
        d.drawString(T("\xE2\x86\x91\xE2\x86\x93/Tab Feld wechseln   Enter speichern   Esc abbrechen   Aa = Gro\xC3\x9F" "buchstabe, Sym = Sonderzeichen",
                       "\xE2\x86\x91\xE2\x86\x93/Tab next field   Enter save   Esc cancel   Aa = upper case, Sym = symbols"),
                     40, SH - 24);
    }
}

static void redraw() {
    switch (screen) {
        case Screen::Main: draw_main(); break;
        case Screen::Menu: draw_menu(); break;
        case Screen::WifiList: draw_wifi_list(false); break;
        case Screen::Edit:
            M5.Display.fillScreen(C_BG);
            osk_draw_keys();
            draw_edit();
            break;
    }
}

static void open_menu() {
    screen = Screen::Menu;
    sel = 0;
    draw_menu();
}

static void open_wifi_list() {
    screen = Screen::WifiList;
    sel = 0;
    draw_wifi_list(true);
    aps = wifi_scan();
    for (size_t i = 0; i < aps.size(); i++) if (aps[i].ssid == cfg.ssid) sel = i;
    draw_wifi_list(false);
}

static void open_edit(const std::string& ssid, int field) {
    ed_val[0] = ssid;
    ed_val[1] = ssid == cfg.ssid ? cfg.pass : "";
    ed_val[2] = cfg.host;
    ed_val[3] = std::to_string(cfg.port);
    ed_val[4] = cfg.token;
    edit_field = field;
    screen = Screen::Edit;
    o_sym = o_shift = o_ctrl = o_alt = false;
    if (portrait) osk_build();
    redraw();
}

static void back_to_main() {
    screen = Screen::Main;
    if (portrait) {
        o_sym = o_shift = o_ctrl = o_alt = false;
        osk_build();
    }
    draw_main();
}

static void save_edit() {
    xSemaphoreTake(cfg_mtx, portMAX_DELAY);
    bool wifi_changed = cfg.ssid != ed_val[0] || cfg.pass != ed_val[1];
    cfg.ssid = ed_val[0];
    cfg.pass = ed_val[1];
    cfg.host = ed_val[2];
    cfg.port = atoi(ed_val[3].c_str()) > 0 ? atoi(ed_val[3].c_str()) : 8822;
    cfg.token = ed_val[4];
    xSemaphoreGive(cfg_mtx);
    cfg_save();
    peer_name[0] = 0;
    if (net_state == Net::TokenBad) net_state = Net::Unreachable;
    cfg_gen = cfg_gen + 1;
    if (wifi_changed) {
        wifi_up = false;
        wifi_apply();
    }
    back_to_main();
}

// run the selected entry in menu and Wi-Fi list (keyboard: Enter, screen: tap)
static void menu_activate() {
    if (screen == Screen::Menu) {
        switch (sel) {
            case 0: open_wifi_list(); return;
            case 1: open_edit(cfg.ssid, 2); return;
            case 2:
                if (portrait) cfg.prot ^= 2; else cfg.rot ^= 2;
                cfg_save();
                apply_layout(portrait);
                draw_menu();
                return;
            case 3:
                cfg.lang = cfg.lang ? 0 : 1;
                cfg_save();
                if (portrait) osk_build();   // relabel the keys
                last_status.clear();
                draw_menu();
                return;
            default: back_to_main(); return;
        }
    } else if (screen == Screen::WifiList) {
        int n = aps.size();
        if (sel < n) open_edit(aps[sel].ssid, 1);
        else if (sel == n) open_wifi_list();
        else if (cfg.ssid.empty()) back_to_main();
        else open_menu();
    }
}

// ---------------------------------------------------------------- Handling keys (Tab5 Keyboard)
static void release_remote() {   // release everything that is still held on the Cardputer
    for (auto& di : down_info) {
        if (di.code) send_key(di.code, 0);
        for (int i = 0; i < di.n_extra; i++) send_key(di.extra[i], 0);
        di = {0, {0}, 0};
    }
    for (auto* m : mods) {
        if (m->held && m->code) send_key(m->code, 0);
        m->held = m->sticky = false;
    }
}

static void menu_key(int id, const KMap& k) {
    if (screen == Screen::Menu) {
        if (id == KID_UP) sel = (sel + MENU_N - 1) % MENU_N;
        else if (id == KID_DN || id == KID_TAB) sel = (sel + 1) % MENU_N;
        else if (id == KID_ESC) { back_to_main(); return; }
        else if (id == KID_ENT) { menu_activate(); return; }
        else return;
        draw_menu();
    } else if (screen == Screen::WifiList) {
        int n = wifi_rows();
        if (id == KID_UP) sel = (sel + n - 1) % n;
        else if (id == KID_DN) sel = (sel + 1) % n;
        else if (id == KID_TAB) { open_wifi_list(); return; }
        else if (id == KID_ESC) { if (cfg.ssid.empty()) back_to_main(); else open_menu(); return; }
        else if (id == KID_ENT) { menu_activate(); return; }
        else return;
        draw_wifi_list(false);
    } else if (screen == Screen::Edit) {
        std::string& v = ed_val[edit_field];
        bool sym = active(m_sym), sh = active(m_shift);
        if (id == KID_ESC) { back_to_main(); return; }
        if (id == KID_ENT) { save_edit(); return; }
        if (id == KID_UP) edit_field = (edit_field + 4) % 5;
        else if (id == KID_DN || id == KID_TAB) edit_field = (edit_field + 1) % 5;
        else if (id == KID_BS || id == KID_DEL) { if (!v.empty()) v.pop_back(); }
        else {
            const char* c = sym && k.sym ? k.sym : sh && k.chs ? k.chs : k.ch;
            if (!c) return;
            v += c;
            m_shift.sticky = m_sym.sticky = false;
        }
        draw_edit();
    }
}

static void on_key(int id, bool down) {
    const KMap& k = kmap[id];
    if (Mod* m = mod_for(id)) {
        if (down) {
            m->was_sticky = m->sticky;
            m->sticky = false;
            m->held = true;
            m->used = false;
            if (m->code && m != &m_shift && screen == Screen::Main) send_key(m->code, 1);   // Aa only acts together with the next key
        } else {
            if (m->held && m->code && m != &m_shift && screen == Screen::Main) send_key(m->code, 0);
            m->held = false;
            if (!m->used && !m->was_sticky) m->sticky = true;   // tapped briefly -> latch
        }
        if (screen == Screen::Main) draw_bar(true);
        return;
    }
    if (down) for (auto* m : mods) if (m->held) m->used = true;

    // Sym + Esc opens the menu (not sent to the Cardputer)
    if (down && id == KID_ESC && active(m_sym) && screen == Screen::Main) {
        m_sym.sticky = false;
        release_remote();
        open_menu();
        return;
    }
    if (screen != Screen::Main) {
        if (down) menu_key(id, k);
        return;
    }
    if (down) {
        DownInfo& di = down_info[id];
        di = {0, {0}, 0};
        bool sym = active(m_sym), sh = active(m_shift);
        // press latched Ctrl/Alt along with this one key
        for (Mod* m : {&m_ctrl, &m_alt}) {
            if (m->sticky && !m->held) {
                send_key(m->code, 1);
                di.extra[di.n_extra++] = m->code;
                m->sticky = false;
            }
        }
        if (sym && k.symcode) {
            di.code = k.symcode;
        } else if (sym && k.sym) {
            send_char(k.sym);
        } else if (sh && k.code >= 2 && k.code <= 11 && k.chs) {
            send_char(k.chs);   // Aa + digit = symbol (the Cardputer has its own codes for those)
        } else if (k.code) {
            di.code = k.code;
        } else if (k.ch) {
            send_char(sh && k.chs ? k.chs : k.ch);
        }
        if (di.code) {
            if (sh) {   // Aa: shift only around this key
                send_key(42, 1);
                di.extra[di.n_extra++] = 42;
            }
            send_key(di.code, 1);
        }
        if (m_shift.sticky) m_shift.sticky = false;
        if (!di.code) {   // characters have already been typed completely
            for (int i = 0; i < di.n_extra; i++) send_key(di.extra[i], 0);
            di.n_extra = 0;
        }
        if (m_sym.sticky) m_sym.sticky = false;
        draw_bar(true);
    } else {
        DownInfo& di = down_info[id];
        if (di.code) send_key(di.code, 0);
        for (int i = 0; i < di.n_extra; i++) send_key(di.extra[i], 0);
        di = {0, {0}, 0};
    }
}

// ---------------------------------------------------------------- On-screen keyboard: touches
struct TouchTrack { int id; int key; std::vector<int> mods; bool active; };
static TouchTrack tracks[5];

static void osk_release_latch() {
    bool redraw_all = o_shift;
    bool any = o_shift || o_ctrl || o_alt;
    o_shift = o_ctrl = o_alt = false;
    if (!any) return;
    for (auto& k : okeys)
        if (k.d.kind == O_CTRL || k.d.kind == O_ALT || k.d.kind == O_SHIFT || (redraw_all && k.d.kind == O_CODE && k.d.chs))
            osk_draw_key(k);
}

static void osk_release_all() {   // on orientation change: release held on-screen keys
    for (auto& t : tracks) {
        if (t.active && t.key >= 0 && t.key < (int)okeys.size() && screen == Screen::Main && okeys[t.key].d.kind == O_CODE) {
            send_key(okeys[t.key].d.code, 0);
            for (int m : t.mods) send_key(m, 0);
        }
        t = {-1, -1, {}, false};
    }
}

static void osk_edit_input(const OKey& k) {
    std::string& v = ed_val[edit_field];
    if (k.d.code == 14) { if (!v.empty()) v.pop_back(); }
    else if (k.d.code == 28 || k.d.code == 15) edit_field = (edit_field + 1) % 5;
    else if (k.d.kind == O_CHAR) v += k.d.ch;
    else if (k.d.ch) v += o_shift && k.d.chs ? k.d.chs : k.d.ch;
    if (k.d.kind == O_CHAR || k.d.ch) osk_release_latch();
    draw_edit();
}

static void osk_key_down(int ti, int ki) {
    OKey& k = okeys[ki];
    TouchTrack& t = tracks[ti];
    switch (k.d.kind) {
        case O_SHIFT: o_shift = !o_shift; for (auto& kk : okeys) osk_draw_key(kk); return;
        case O_CTRL: o_ctrl = !o_ctrl; osk_draw_key(k); return;
        case O_ALT: o_alt = !o_alt; osk_draw_key(k); return;
        case O_SYM: o_sym = !o_sym; osk_build(); osk_draw_keys(); return;
        default: break;
    }
    k.down = true;
    osk_draw_key(k);
    t.key = ki;
    if (screen == Screen::Edit) { osk_edit_input(k); return; }
    if (k.d.kind == O_CHAR) {   // symbols: translated by the server
        if (o_ctrl) send_key(29, 1);
        send_char(k.d.ch);
        if (o_ctrl) send_key(29, 0);
        osk_release_latch();
        return;
    }
    if (o_shift && k.d.code >= 2 && k.d.code <= 11 && k.d.chs) {   // Shift + digit = symbol
        send_char(k.d.chs);
        osk_release_latch();
        t.key = ki;
        t.mods.clear();
        return;
    }
    t.mods.clear();
    if (o_ctrl) t.mods.push_back(29);
    if (o_alt) t.mods.push_back(56);
    if (o_shift) t.mods.push_back(42);
    for (int m : t.mods) send_key(m, 1);
    send_key(k.d.code, 1);
}

static void osk_key_up(int ti) {
    TouchTrack& t = tracks[ti];
    if (t.key < 0 || t.key >= (int)okeys.size()) return;
    OKey& k = okeys[t.key];
    k.down = false;
    osk_draw_key(k);
    if (screen == Screen::Main && k.d.kind == O_CODE) {
        send_key(k.d.code, 0);
        for (int m : t.mods) send_key(m, 0);
        if (!t.mods.empty()) osk_release_latch();
    }
    t.mods.clear();
    t.key = -1;
}

static int osk_key_at(int x, int y) {
    for (size_t i = 0; i < okeys.size(); i++) {
        auto& k = okeys[i];
        if (x >= k.x - 3 && x < k.x + k.w + 3 && y >= k.y - 3 && y < k.y + k.h + 3) return i;
    }
    return -1;
}

// taps outside the on-screen keyboard (both orientations)
static void tap(int x, int y) {
    if (screen == Screen::Main) {
        if (y < BAR_H && (!portrait || x > SW - 120)) open_menu();
    } else if (screen == Screen::Menu || screen == Screen::WifiList) {
        int i = (y - ROW_Y0) / ROW_PITCH;
        int n = screen == Screen::Menu ? MENU_N : wifi_rows();
        if (y >= ROW_Y0 && i >= 0 && i < n) {
            sel = i;
            menu_activate();
        }
    } else if (screen == Screen::Edit && portrait) {
        int by = ed_btn_y();
        if (y >= by && y < KB_Y) {
            if (x < SW / 2) save_edit();
            else back_to_main();
            return;
        }
        for (int f = 0; f < 5; f++) {
            if (y >= ed_y(f) && y < ed_y(f) + ed_h() + 8) {
                if (f == 0) { open_wifi_list(); return; }
                edit_field = f;
                draw_edit();
                return;
            }
        }
    }
}

static void handle_touch() {
    lgfx::touch_point_t pts[5];
    int n = M5.Display.getTouch(pts, 5);   // already in screen coordinates
    bool seen[5] = {false};
    for (int i = 0; i < n; i++) {
        auto& p = pts[i];
        int slot = -1;
        for (int s = 0; s < 5; s++) if (tracks[s].active && tracks[s].id == p.id) { slot = s; break; }
        if (slot < 0) {   // new touch
            for (int s = 0; s < 5; s++) if (!tracks[s].active) { slot = s; break; }
            if (slot < 0) continue;
            tracks[slot] = {p.id, -1, {}, true};
            bool on_osk = portrait && screen != Screen::Menu && screen != Screen::WifiList && p.y >= KB_Y;
            if (on_osk) {
                int ki = osk_key_at(p.x, p.y);
                if (ki >= 0) osk_key_down(slot, ki);
            } else {
                tap(p.x, p.y);
                // screen changed: drop old touch tracks
                for (int s = 0; s < 5; s++) if (s != slot) tracks[s].active = false;
            }
        }
        seen[slot] = true;
    }
    for (int s = 0; s < 5; s++) {
        if (tracks[s].active && !seen[s]) {
            osk_key_up(s);
            tracks[s].active = false;
        }
    }
}

// ---------------------------------------------------------------- Power button
// On the Tab5 the power button briefly cuts the supply of the board (then restarts, reason
// ESP_RST_WDT). Neither LP memory nor the IO expanders survive this, but the RTC RX8130 (0x32)
// does. Every 2 s the firmware writes into its 4 bytes of user RAM (0x20-0x23):
// marker 0xA5, state (1 on / 0 off) and the second within the hour.
// After a button restart: entry at most 8 s old -> button pressed while running -> toggle.
// Older (e.g. after switching off with a double press) -> start normally.
static constexpr uint8_t RTC_ADDR = 0x32;

static int rtc_secs() {   // second within the hour (0-3599) or -1
    uint8_t b[2];
    if (!M5.In_I2C.readRegister(RTC_ADDR, 0x10, b, 2, 400000)) return -1;
    auto bcd = [](uint8_t v) { return (v >> 4) * 10 + (v & 15); };
    return bcd(b[1] & 0x7F) * 60 + bcd(b[0] & 0x7F);
}

static void rtc_mark(bool on) {
    int t = rtc_secs();
    if (t < 0) return;
    uint8_t r[4] = {0xA5, (uint8_t)(on ? 1 : 0), (uint8_t)(t >> 8), (uint8_t)t};
    M5.In_I2C.writeRegister(RTC_ADDR, 0x20, r, 4, 400000);
}

static bool decide_power_off() {   // call after M5.begin()
    esp_reset_reason_t why = esp_reset_reason();
    uint8_t r[4] = {0};
    bool ok = M5.In_I2C.readRegister(RTC_ADDR, 0x20, r, 4, 400000);
    int now = rtc_secs();
    int then = r[2] << 8 | r[3];
    int age = (ok && r[0] == 0xA5 && now >= 0) ? (now - then + 3600) % 3600 : -1;
    bool fresh = age >= 0 && age <= 8;
    bool was_on = r[1] == 1;
    bool off = why == ESP_RST_WDT && fresh && was_on;   // pressed while running -> off; while off -> on
    ESP_LOGI(TAG, "reset reason %d, RTC entry %02x %02x, age %d s (%s) -> %s", (int)why, r[0], r[1], age,
             !fresh ? "old/empty" : was_on ? "was on" : "was off", off ? "off" : "on");
    rtc_mark(!off);
    return off;
}

static void power_down() {
    // display dark, keyboard LEDs off, Wi-Fi chip unpowered; wait for the next button press
    M5.Display.setBrightness(0);
    M5.Display.sleep();
    kb_i2c.begin(I2C_NUM_0, GPIO_NUM_0, GPIO_NUM_1);
    uint8_t v;
    if (kb_rd(0x00, &v)) {
        kb_wr(0x11, 1);
        kb_leds(0, 0, 0);
    }
    M5.getIOExpander(1).digitalWrite(0, false);   // WLAN_PWR_EN (PI4IOE 0x44, P0)
    // No deep sleep: in deep sleep the button does not trigger a restart (the Tab5 would stay off).
    // The processor idles until the button triggers the next restart.
    ESP_LOGI(TAG, "off – press the button to switch on");
    for (;;) {
        rtc_mark(false);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

// ---------------------------------------------------------------- Start
extern "C" void app_main(void) {
    auto mc = M5.config();
    M5.begin(mc);   // also powers the ESP32-C6 (Wi-Fi) via the IO expanders
    if (decide_power_off()) power_down();
    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    cfg_load();
    auto& d = M5.Display;
    C_BG = d.color888(0x14, 0x16, 0x1a);
    C_PANEL = d.color888(0x1f, 0x23, 0x2b);
    C_LINE = d.color888(0x2c, 0x31, 0x3b);
    C_FG = d.color888(0xe6, 0xe8, 0xec);
    C_DIM = d.color888(0x9a, 0xa1, 0xad);
    C_ACC = d.color888(0xf5, 0xc5, 0x42);
    C_BAD = d.color888(0xff, 0x6b, 0x6b);
    C_OK = d.color888(0x5f, 0xd3, 0x8a);

    cfg_mtx = xSemaphoreCreateMutex();
    fb_mtx = xSemaphoreCreateMutex();
    fb = (uint16_t*)heap_caps_calloc(FW * FH, 2, MALLOC_CAP_SPIRAM);
    scaled = (uint16_t*)heap_caps_malloc(FW * 4 * FH * 4 * 2, MALLOC_CAP_SPIRAM);   // enough for up to 4x
    key_q = xQueueCreate(64, sizeof(KeyEv));
    kb_q = xQueueCreate(64, sizeof(KbEv));
    for (auto& t : tracks) t = {-1, -1, {}, false};

    // look for the keyboard, then pick the orientation: landscape with keyboard, portrait without
    xTaskCreatePinnedToCore(kb_task, "kb", 4 * 1024, nullptr, 7, nullptr, 0);
    for (int i = 0; i < 50 && !kb_checked; i++) vTaskDelay(pdMS_TO_TICKS(10));
    apply_layout(!kb_present);
    d.setBrightness(160);
    d.fillScreen(C_BG);
    d.setFont(&fonts::lgfxJapanGothicP_36);
    d.setTextDatum(middle_center);
    d.setTextColor(C_FG, C_BG);
    d.drawString(T("CardLink startet \xE2\x80\xA6", "CardLink starting \xE2\x80\xA6"), SW / 2, SH / 2);

    bool wifi_ok = wifi_init();
    ESP_LOGI(TAG, "CardLink %s, keyboard %s, Wi-Fi %s", VERSION, kb_present ? "yes" : "no", wifi_ok ? "ok" : "MISSING");
    xTaskCreatePinnedToCore(stream_task, "stream", 24 * 1024, nullptr, 5, nullptr, 1);
    xTaskCreatePinnedToCore(key_task, "keys", 8 * 1024, nullptr, 6, nullptr, 1);

    if (!wifi_ok) {
        draw_main();
        overlay(T("WLAN-Chip (ESP32-C6) antwortet nicht", "Wi-Fi chip (ESP32-C6) not responding"));
    } else if (cfg.ssid.empty()) {
        open_wifi_list();
    } else {
        draw_main();
    }

    uint32_t kb_change_ms = 0, rtc_ms = 0;
    for (;;) {
        if (lgfx::millis() - rtc_ms >= 2000) {
            rtc_ms = lgfx::millis();
            rtc_mark(true);
            batt_poll();
        }
        KbEv ev;
        while (xQueueReceive(kb_q, &ev, 0) == pdTRUE) {
            ESP_LOGD(TAG, "key %d %s", ev.id, ev.down ? "down" : "up");
            if (!portrait) on_key(ev.id, ev.down);
        }
        // keyboard (un)plugged -> switch orientation (after 300 ms of quiet, against flaky contacts)
        bool want_portrait = !kb_present;
        uint32_t now = lgfx::millis();
        if (want_portrait != portrait) {
            if (!kb_change_ms) kb_change_ms = now;
            if (now - kb_change_ms > 300) {
                kb_change_ms = 0;
                release_remote();
                osk_release_all();
                apply_layout(want_portrait);
                last_status.clear();
                redraw();
            }
        } else {
            kb_change_ms = 0;
        }
        M5.update();
        handle_touch();
        if (screen == Screen::Main) {
            draw_bar(false);
            draw_mirror();
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
