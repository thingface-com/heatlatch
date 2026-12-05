// HeatLatch: a water thermostat on its own board (../hardware): ESP-12F, a DS18B20 on GPIO5 and
// two independent controls - relay 1 (GPIO13) COOLS and relay 2 (GPIO12) HEATS, each with its own
// temperatures. There is no display: the state goes to the serial console and to the browser; the
// settings are changed in the browser (/config), on the serial console or with the FLASH button,
// and are kept in flash. With no network, the board opens a portal (WiFiManager) to pick the Wi-Fi
// from a phone. The board's two dry-contact inputs (J6) are not used by this firmware.
#include <Arduino.h>
#include <stdarg.h>
#include <time.h>
#include <EEPROM.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266mDNS.h>
#include <WiFiManager.h>
#include <OneWire.h>
#include <DallasTemperature.h>

#include "cloud.h"
#include "cloud_schedule.h"
#include "control.h"
#include "i18n.h"
#include "settings.h"

// Optional: src/secrets.h (not in git) with WIFI_SSID and WIFI_PASSWORD, used only while the flash
// has no saved network. Without it, the network is picked in the portal.
#if __has_include("secrets.h")
#include "secrets.h"
#endif

// --- Board pins (../hardware/firmware_pinout.md) ---
static const uint8_t SENSOR_PIN = 5;   // DS18B20; 4.7k pull-up on the board
static const uint8_t RELAY1_PIN = 13;  // J4: cool
static const uint8_t RELAY2_PIN = 12;  // J5: heat
static const uint8_t BUTTON_PIN = 0;   // FLASH; 10k pull-up on the board
static const uint8_t LED_PIN = 2;      // the ESP-12F's blue LED, lit on LOW (a boot pin)

// The board's relays turn on with a HIGH level (NPN transistor on the base).
static const bool RELAY_ACTIVE_LOW = false;

// --- Timing ---
static const uint32_t CONVERSION_MS = 800;      // 12 bits = 750 ms
static const uint8_t SENSOR_FAILURES_MAX = 3;   // bad readings in a row = failure
static const uint32_t BUTTON_DEBOUNCE_MS = 30;
static const uint32_t SAVE_AFTER_MS = 5000;     // spares the flash while adjusting
static const uint32_t SERIAL_STATUS_MS = 5000;
static const float BUTTON_STEP = 0.5f;

// From the factory both are disabled: nothing turns on before someone configures it.
static const Config DEFAULT_CONFIG = {
    {false, 28.0f, 27.0f, false, 60},  // cool (relay 1): on at 28, off at 27, 60 s before turning on again
    {false, 24.0f, 25.0f, false, 10},  // heat (relay 2): on at 24, off at 25, 10 s before turning on again
};

// --- Network: the DHCP hostname, the mDNS name (http://heatlatch.local) and the portal's network ---
static const char* NETWORK_NAME = "heatlatch";
static const char* PORTAL_PASSWORD = "heatlatch";    // the portal's network (WPA2 needs 8 or more)
static const uint16_t HTTP_PORT = 80;
static const uint32_t WIFI_PORTAL_AFTER_MS = 90000;  // no network for 90 s: open the portal
static const uint16_t PORTAL_TIMEOUT_S = 180;        // it closes by itself (and the network is tried again)
static const uint16_t WIFI_CONNECT_S = 20;           // how long to wait for the network picked in the portal

// --- What is kept in flash (emulated EEPROM) ---
// "HLT1": the two controls. "TRM3" is the same record as written by pre-release firmware, still read.
static const uint32_t SAVED_MAGIC = 0x484c5431;
static const uint32_t SAVED_MAGIC_LEGACY = 0x54524d33;
struct Saved {
    uint32_t magic;
    Control cool;
    Control heat;
};
// "HLLG": the language of the owner's ThingFace account, right after the controls.
static const uint32_t SAVED_LANG_MAGIC = 0x484c4c47;
struct SavedLang {
    uint32_t magic;
    uint8_t lang;
};

OneWire one_wire(SENSOR_PIN);
DallasTemperature sensors(&one_wire);
ESP8266WebServer server(HTTP_PORT);
WiFiManager wm;
static bool wifi_connected = false;
static bool mdns_started = false;
static bool portal_open = false;
static bool server_running = false;
static uint32_t no_network_since = 0;
static uint32_t portal_requested_at = 0;  // asked in the browser: it opens after the reply is sent

static Config config = DEFAULT_CONFIG;
// NAN = no first reading yet: the relays stay as they are (off at boot).
// Only SENSOR_FAILURES_MAX bad readings in a row count as a failure.
static float temperature = NAN;
static bool sensor_failed = false;
static uint8_t sensor_failures = 0;
static uint32_t conversion_started = 0;

// off_since_ms = 0: the wait before turning on counts from boot (it protects the compressor in a
// short power cut)
struct Relay {
    uint8_t pin;
    const char* name;
    RelayState state;
};
static Relay relays[2] = {{RELAY1_PIN, "cool", {false, false, 0}}, {RELAY2_PIN, "heat", {false, false, 0}}};

static bool button_down = false;
static uint32_t button_changed_at = 0;
static uint32_t button_pressed_at = 0;
static bool button_raw_before = false;

static bool config_dirty = false;
static uint32_t config_changed_at = 0;
static uint32_t serial_status_at = 0;
static String serial_line;
static String reset_reason;  // ESP.getResetReason() at boot: "Power On", "Exception", "Hardware Watchdog"...
// Where it happened, when the reset came from an exception or a watchdog: "exccause=28
// epc1=0x40201234 excvaddr=0x00000000" (epc1 goes to addr2line with the firmware.elf of the same
// version); empty otherwise.
static char reset_detail[64] = "";

// --- Language of the local pages (i18n.h) ---
static bool owner_lang_known = false;
static Lang owner_lang = Lang::en;
static Lang page_lang = Lang::en;  // the language of the page being written
// A text of the page being written, in its language; both live in flash.
#define TR(english, portuguese) (page_lang == Lang::pt ? PSTR(portuguese) : PSTR(english))

static void page_lang_pick() {
    page_lang = owner_lang_known ? owner_lang : lang_from_accept_language(server.header("Accept-Language").c_str());
}

static Control& control_of(uint8_t i) {
    return i == 0 ? config.cool : config.heat;
}

static void relay_apply(uint8_t pin, bool on) {
    digitalWrite(pin, (on != RELAY_ACTIVE_LOW) ? HIGH : LOW);
}

static const char* sensor_state() {
    return sensor_failed ? "fault" : isnan(temperature) ? "reading" : "ok";
}

// disabled | on | waiting (the minimum off time or the other relay holds it) | off
static const char* relay_status(uint8_t i) {
    const RelayState& s = relays[i].state;
    if (!control_of(i).enabled) return "disabled";
    if (s.on) return "on";
    if (s.wanted) return "waiting";
    return "off";
}

// Seconds left until the minimum off time allows turning on again (since the last turn-off or the
// boot, as in relay_step); 0 with the relay on or the time already served.
static uint32_t relay_wait_s(uint8_t i) {
    const RelayState& s = relays[i].state;
    if (s.on) return 0;
    uint32_t min_off_ms = (uint32_t)control_of(i).min_off_s * 1000u;
    uint32_t elapsed = millis() - s.off_since_ms;
    return elapsed >= min_off_ms ? 0 : (min_off_ms - elapsed + 999) / 1000;
}

static String wifi_saved_network() {
    return WiFi.SSID();  // off the network, the saved SSID
}

// A number from the serial console; the rules (comma accepted, empty and garbage rejected) are
// those of parse_number (settings.h), the same as the browser's and the cloud's.
static bool read_number(const String& text, float& value) {
    return parse_number(text.c_str(), text.length(), value);
}

static bool read_seconds(const String& text, uint16_t& value) {
    return parse_seconds(text.c_str(), text.length(), value);
}

static const char* reject_text(Reject r) {
    switch (r) {
        case Reject::none: return "ok";
        case Reject::cool_range: return "cool: each temperature from 0 to 100, 0.2 to 10 apart";
        case Reject::cool_order: return "cool: 'on' must be higher than 'off'";
        case Reject::heat_range: return "heat: each temperature from 0 to 100, 0.2 to 10 apart";
        case Reject::heat_order: return "heat: 'on' must be lower than 'off'";
        case Reject::min_off: return "minimum off time from 0 to 3600 s";
        case Reject::overlap:
            return "heat must turn off no higher than the temperature where cool turns off (or the two fight)";
        case Reject::both_on_fault: return "only one of the two may turn on when the sensor fails";
    }
    return "?";
}

static void config_changed();

// Replaces the whole configuration; an invalid one is rejected, with the reason.
static Reject config_apply(const Config& updated, const char* source) {
    Reject r = config_validate(updated);
    if (r != Reject::none) {
        Serial.printf("rejected (%s): %s\n", source, reject_text(r));
        return r;
    }
    config = updated;
    Serial.printf("configuration changed (%s)\n", source);
    config_changed();
    return r;
}

static String html_escape(const String& s) {
    String r;
    r.reserve(s.length() + 8);
    for (char c : s) {
        if (c == '<') r += "&lt;";
        else if (c == '>') r += "&gt;";
        else if (c == '&') r += "&amp;";
        else if (c == '"') r += "&quot;";
        else r += c;
    }
    return r;
}

// One line, key=value, easy to read on the serial console and to filter with grep.
static void status_print() {
    char wifi[96];
    if (portal_open) {
        snprintf(wifi, sizeof(wifi), "portal:%s ip=%s", NETWORK_NAME, WiFi.softAPIP().toString().c_str());
    } else if (wifi_connected) {
        snprintf(wifi, sizeof(wifi), "%s ip=%s rssi=%d", wifi_saved_network().c_str(),
                 WiFi.localIP().toString().c_str(), WiFi.RSSI());
    } else if (wifi_saved_network().length() > 0) {
        snprintf(wifi, sizeof(wifi), "searching:%s", wifi_saved_network().c_str());
    } else {
        snprintf(wifi, sizeof(wifi), "no-saved-network");
    }
    Serial.printf("temperature=%s cool=%s[%.1f>%.1f] heat=%s[%.1f<%.1f] wifi=%s heap=%u up=%lus\n",
                  sensor_failed ? "fault" : isnan(temperature) ? "reading" : String(temperature, 2).c_str(),
                  relay_status(0), config.cool.on_at, config.cool.off_at, relay_status(1), config.heat.on_at,
                  config.heat.off_at, wifi, ESP.getFreeHeap(), (unsigned long)(millis() / 1000));
}

static void config_print() {
    for (uint8_t i = 0; i < 2; i++) {
        const Control& c = control_of(i);
        Serial.printf("%s (relay %u): %s, on at %.1f, off at %.1f, minimum off time %u s, when the sensor fails "
                      "%s; now %s\n",
                      relays[i].name, i + 1, c.enabled ? "enabled" : "disabled", c.on_at, c.off_at, c.min_off_s,
                      c.on_if_sensor_fails ? "on" : "off", relay_status(i));
    }
}

// --- HTTP ---

bool heatlatch_relays_on() {
    return relays[0].state.on || relays[1].state.on;
}

// The state as JSON: GET /state and the cloud's state message. With no valid reading,
// "temperature" is null and "sensor" says why ("reading" at boot, "fault" with no sensor).
// Returns the size, like snprintf.
int heatlatch_state_json(char* body, size_t cap) {
    bool valid = !sensor_failed && !isnan(temperature);
    return snprintf(body, cap,
             "{\"temperature\":%s,\"sensor\":\"%s\","
             "\"cool\":{\"enabled\":%s,\"on_at\":%.1f,\"off_at\":%.1f,\"min_off_s\":%u,\"on_if_sensor_fails\":%s,"
             "\"state\":\"%s\",\"relay\":%s,\"wait_s\":%lu},"
             "\"heat\":{\"enabled\":%s,\"on_at\":%.1f,\"off_at\":%.1f,\"min_off_s\":%u,\"on_if_sensor_fails\":%s,"
             "\"state\":\"%s\",\"relay\":%s,\"wait_s\":%lu},"
             "\"wifi_rssi\":%d,\"ip\":\"%s\",\"uptime_s\":%lu,"
             "\"reset_reason\":\"%s\",\"reset_detail\":\"%s\",\"heap\":%u}",
             valid ? String(temperature, 2).c_str() : "null", sensor_state(),
             config.cool.enabled ? "true" : "false", config.cool.on_at, config.cool.off_at, config.cool.min_off_s,
             config.cool.on_if_sensor_fails ? "true" : "false", relay_status(0),
             relays[0].state.on ? "true" : "false", (unsigned long)relay_wait_s(0),
             config.heat.enabled ? "true" : "false", config.heat.on_at, config.heat.off_at, config.heat.min_off_s,
             config.heat.on_if_sensor_fails ? "true" : "false", relay_status(1),
             relays[1].state.on ? "true" : "false", (unsigned long)relay_wait_s(1),
             WiFi.RSSI(), wifi_connected ? WiFi.localIP().toString().c_str() : "",
             (unsigned long)(millis() / 1000), reset_reason.c_str(), reset_detail, ESP.getFreeHeap());
}

// GET /state
static void http_state() {
    char body[700];
    heatlatch_state_json(body, sizeof(body));
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", body);
}

// What changes slowly in the state (relays, sensor, configuration): when it changes, the cloud
// sends the state right away; the temperature and the rest go at the regular period.
uint32_t heatlatch_state_signature() {
    uint32_t h = FNV1A_INIT;
    for (uint8_t i = 0; i < 2; i++) {
        const char* status = relay_status(i);
        h = fnv1a(h, status, strlen(status));
        h = fnv1a(h, &relays[i].state.on, sizeof(bool));
        const Control& c = control_of(i);
        h = fnv1a(h, &c.enabled, sizeof(c.enabled));
        h = fnv1a(h, &c.on_at, sizeof(c.on_at));
        h = fnv1a(h, &c.off_at, sizeof(c.off_at));
        h = fnv1a(h, &c.on_if_sensor_fails, sizeof(c.on_if_sensor_fails));
        h = fnv1a(h, &c.min_off_s, sizeof(c.min_off_s));
    }
    const char* sensor = sensor_state();
    return fnv1a(h, sensor, strlen(sensor));
}

// --- Pages ---

// The response goes out in pieces (chunked): the pages are over 8 KB and the ESP8266 is short on
// RAM. The fixed text stays in flash (PSTR/PROGMEM) and goes through a buffer of up to 1 KB, which
// is flushed to the network when full. The buffer is allocated once, at the start of the page,
// and freed at the end (kept static it would hold 1 KB all the time, and with the cloud online
// the board runs with only a few KB free); if 1 KB is not available, 512 and 256 are tried.
// Nothing else allocates while a page is being written: a growing String or a malloc for a long
// format would fail silently and drop a piece of the page.
class Page {
public:
    explicit Page(const char* type) {
        server.sendHeader("Cache-Control", "no-store");
        server.setContentLength(CONTENT_LENGTH_UNKNOWN);
        server.send(200, type, "");
        n_ = 0;
        for (size_t c : {(size_t)1024, (size_t)512, (size_t)256}) {
            buf_ = (char*)malloc(c);
            if (buf_ != nullptr) {
                cap_ = c;
                break;
            }
        }
        if (buf_ == nullptr) {
            buf_ = spare_;
            cap_ = sizeof(spare_);
            Serial.println(F("http: no memory for the page buffer; sending in 64 B pieces"));
        }
    }
    ~Page() {
        if (buf_ != spare_) free(buf_);
    }
    Page(const Page&) = delete;
    Page& operator=(const Page&) = delete;
    void add(const char* s) { put(s, strlen(s), false); }
    void add(const String& s) { put(s.c_str(), s.length(), false); }
    void add_P(PGM_P s) { put(s, strlen_P(s), true); }
    // formats straight into what is left of the buffer; if it does not fit, flushes and formats
    // into the whole buffer
    void addf_P(PGM_P fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        int n = vsnprintf_P(buf_ + n_, cap_ - n_, fmt, ap);
        va_end(ap);
        if (n < 0) return;
        if ((size_t)n < cap_ - n_) {
            n_ += n;
            return;
        }
        flush();
        va_start(ap, fmt);
        n = vsnprintf_P(buf_, cap_, fmt, ap);
        va_end(ap);
        if (n < 0) return;
        if ((size_t)n < cap_) {
            n_ = n;
            return;
        }
        // larger than the whole buffer: it goes out truncated, and the serial console says so
        n_ = cap_ - 1;
        Serial.printf_P(PSTR("http: a %d B piece was truncated at %u\n"), n, (unsigned)(cap_ - 1));
    }
    void end() {
        flush();
        server.sendContent("");
    }

private:
    void put(const char* s, size_t n, bool flash) {
        while (n > 0) {
            if (n_ == cap_ - 1) flush();
            size_t k = cap_ - 1 - n_ < n ? cap_ - 1 - n_ : n;
            if (flash) {
                memcpy_P(buf_ + n_, s, k);
            } else {
                memcpy(buf_ + n_, s, k);
            }
            n_ += k, s += k, n -= k;
        }
    }
    void flush() {
        if (n_ == 0) return;
        server.sendContent(buf_, n_);
        n_ = 0;
    }
    static char spare_[64];
    char* buf_ = nullptr;
    size_t cap_ = 0;
    size_t n_;
};
char Page::spare_[64];

static const char CSS[] PROGMEM = R"CSS(
:root{color-scheme:dark;--c081a2e:#081A2E;--c0f1215:#0F1215;--c12261b:#12261B;--c16263a:#16263A;--c171c21:#171C21;--c1e252c:#1E252C;--c232a31:#232A31;--c245a3a:#245A3A;--c25507f:#25507F;--c262d34:#262D34;--c2a1517:#2A1517;--c2a1608:#2A1608;--c2b333b:#2B333B;--c2e363e:#2E363E;--c33241a:#33241A;--c39424b:#39424B;--c4c9bf0:#4C9BF0;--c5a2a2a:#5A2A2A;--c5bd28c:#5BD28C;--c6b2c31:#6B2C31;--c7a4a22:#7A4A22;--c7fc0ff:#7FC0FF;--c8a3b3b:#8A3B3B;--c8d98a3:#8D98A3;--c9aa5af:#9AA5AF;--ca6e8c1:#A6E8C1;--cb3daff:#B3DAFF;--cc3cbd2:#C3CBD2;--ce8873d:#E8873D;--ce8ecef:#E8ECEF;--cf07a7a:#F07A7A;--cf2a3a3:#F2A3A3;--cf5b3b3:#F5B3B3;--cffa95e:#FFA95E;--cffb57a:#FFB57A;--cffffff:#FFFFFF}
@media (prefers-color-scheme:light){:root{color-scheme:light;--c081a2e:#081A2E;--c0f1215:#F4F6F8;--c12261b:#E3F4EA;--c16263a:#E1EEFB;--c171c21:#FFFFFF;--c1e252c:#EEF1F4;--c232a31:#E6EAEE;--c245a3a:#9CD3B2;--c25507f:#8DB8E8;--c262d34:#DDE2E7;--c2a1517:#FBE7E7;--c2a1608:#2A1608;--c2b333b:#C9D0D7;--c2e363e:#CBD2D9;--c33241a:#FCEBDD;--c39424b:#B8C0C8;--c4c9bf0:#2F80DA;--c5a2a2a:#E7B0B0;--c5bd28c:#1F9D55;--c6b2c31:#E3A5A5;--c7a4a22:#EBB98C;--c7fc0ff:#1F6FC5;--c8a3b3b:#D98C8C;--c8d98a3:#6B7680;--c9aa5af:#5B6670;--ca6e8c1:#1E6B40;--cb3daff:#1858A0;--cc3cbd2:#3D4750;--ce8873d:#D9731F;--ce8ecef:#12171C;--cf07a7a:#D64545;--cf2a3a3:#C0392B;--cf5b3b3:#9B2C2C;--cffa95e:#F08A30;--cffb57a:#D9731F;--cffffff:#FFFFFF}:root .btn:hover{background:#2A3138}}
*{box-sizing:border-box}
body{margin:0;background:var(--c0f1215);color:var(--ce8ecef);font-family:system-ui,-apple-system,'Segoe UI',sans-serif}
main{max-width:430px;margin:0 auto;padding:24px 20px 40px;display:flex;flex-direction:column;gap:20px}
a{color:var(--c7fc0ff)}a:hover{color:var(--cb3daff)}
h1{margin:0;font-size:30px;font-weight:600;letter-spacing:-.01em}
p{margin:0}
.stack{display:flex;flex-direction:column;gap:2px}
.chip{display:flex;align-items:center;gap:6px;font-size:12px;color:var(--c9aa5af);border:1px solid var(--c262d34);border-radius:999px;padding:6px 10px;white-space:nowrap}
.dot{width:7px;height:7px;border-radius:50%}
.temp{position:relative;display:flex;flex-direction:column;align-items:center;gap:4px;padding:8px 0 4px}
.temp .gear{position:absolute;right:0;top:14px}
.num{display:flex;align-items:flex-start;font-variant-numeric:tabular-nums;line-height:1}
.num b{font-size:96px;font-weight:300;letter-spacing:-.04em}
.num i{font-style:normal;font-size:28px;color:var(--c9aa5af);margin:14px 0 0 6px}
.summary{font-size:14px}
.card{background:var(--c171c21);border:1px solid var(--c262d34);border-radius:16px;padding:16px 18px;display:flex;flex-direction:column;gap:14px}
.card.on-c{border-color:var(--c25507f)}.card.on-h{border-color:var(--c7a4a22)}
.ruler{gap:10px;padding:18px 18px 14px}
.track{position:relative;height:28px}
.track div{position:absolute;top:11px;height:6px;border-radius:3px}
.track .bg{left:0;right:0;background:var(--c232a31)}
.track .mark{top:2px;width:4px;height:24px;margin-left:-2px;border-radius:2px;background:var(--ce8ecef);box-shadow:0 0 0 3px var(--c171c21)}
.scale{position:relative;height:16px;font-size:12px;color:var(--c8d98a3);font-variant-numeric:tabular-nums}
.scale span{position:absolute;transform:translateX(-50%)}
.scale .start{transform:none;left:0}.scale .end{transform:none;right:0}
.legend{display:flex;justify-content:space-between;gap:8px;flex-wrap:wrap;font-size:12px;color:var(--c9aa5af)}
.sensor{display:flex;justify-content:flex-end}
.gear{display:flex;align-items:center;justify-content:center;width:44px;height:44px;margin-left:auto;border:1px solid var(--c262d34);border-radius:12px;background:none;color:var(--cc3cbd2);cursor:pointer;padding:0}
.legend span{display:flex;align-items:center;gap:6px}
.legend i{width:10px;height:4px;border-radius:2px}
.list{display:flex;flex-direction:column;gap:12px}
.head{display:flex;justify-content:space-between;align-items:center;gap:12px}
.ident{display:flex;align-items:center;gap:12px}
.ico{flex:none;width:36px;height:36px;border-radius:10px;display:flex;align-items:center;justify-content:center;background:var(--c1e252c)}
.ico.c{background:var(--c16263a)}.ico.h{background:var(--c33241a)}
.name{display:flex;flex-direction:column;gap:1px}.name b{font-size:17px;font-weight:600}.name small{font-size:12px;color:var(--c8d98a3)}
.pill{font-size:13px;font-weight:600;padding:6px 12px;border-radius:999px;color:var(--cc3cbd2);background:var(--c232a31);white-space:nowrap}
.pill.on-c{color:var(--c081a2e);background:var(--c4c9bf0)}.pill.on-h{color:var(--c2a1608);background:var(--cffa95e)}
.pill.dis{color:var(--c8d98a3);background:transparent;box-shadow:inset 0 0 0 1px var(--c2e363e)}
.two{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:12px}
.val{display:flex;flex-direction:column;gap:2px;font-variant-numeric:tabular-nums}
.val span{font-size:12px;color:var(--c8d98a3)}.val b{font-size:20px;font-weight:400}
.note{font-size:12px;color:var(--c8d98a3)}
.btn{display:flex;align-items:center;justify-content:center;gap:8px;width:100%;min-height:52px;border:0;border-radius:14px;background:var(--ce8ecef);color:var(--c0f1215);font:inherit;font-size:16px;font-weight:600;text-decoration:none;cursor:pointer}
a.btn:hover{color:var(--c0f1215);background:var(--cffffff)}
.btn2{width:100%;min-height:48px;border:1px solid var(--c39424b);border-radius:12px;background:transparent;color:var(--ce8ecef);font:inherit;font-size:15px;font-weight:500;cursor:pointer}
.foot{display:flex;justify-content:space-between;align-items:center;gap:12px;font-size:12px;color:var(--c8d98a3)}
.card.info{padding:10px 14px;gap:6px;border-radius:14px}
.foot a{color:var(--c7fc0ff);text-decoration:none}.foot a:hover{color:var(--cb3daff)}
.foot span{display:flex;align-items:center;gap:6px}
.back{align-self:flex-start;display:flex;align-items:center;gap:6px;min-height:44px;font-size:15px;text-decoration:none}
.notice{display:flex;gap:10px;align-items:flex-start;border-radius:14px;padding:14px 16px;font-size:14px}
.notice svg{flex:none;margin-top:1px}
.notice.ok{background:var(--c12261b);border:1px solid var(--c245a3a);color:var(--ca6e8c1)}
.notice.err{background:var(--c2a1517);border:1px solid var(--c6b2c31);color:var(--cf5b3b3)}
form{margin:0;display:flex;flex-direction:column;gap:16px}
fieldset{margin:0;min-width:0;border:1px solid var(--c262d34);border-radius:18px;background:var(--c171c21);padding:18px;display:flex;flex-direction:column;gap:18px}
.sr{position:absolute;width:1px;height:1px;overflow:hidden;clip:rect(0 0 0 0)}
.toggle{display:flex;align-items:center;gap:10px;min-height:44px;font-size:14px;color:var(--cc3cbd2);cursor:pointer}
.switch{appearance:none;-webkit-appearance:none;flex:none;width:48px;height:28px;margin:0;border-radius:999px;background:var(--c2b333b);position:relative;cursor:pointer;transition:background .15s}
.switch::after{content:"";position:absolute;top:3px;left:3px;width:22px;height:22px;border-radius:50%;background:var(--cc3cbd2);transition:left .15s}
.switch:checked::after{left:23px;background:var(--cffffff)}
.switch.c:checked{background:var(--c4c9bf0)}.switch.h:checked{background:var(--ce8873d)}
.switch:focus-visible,.field input:focus-visible{outline:2px solid var(--c7fc0ff);outline-offset:2px}
.field-label{display:flex;flex-direction:column;gap:6px;font-size:13px;color:var(--c9aa5af)}
.field{display:flex;align-items:center;background:var(--c0f1215);border:1px solid var(--c2e363e);border-radius:12px;padding:0 12px;min-height:48px}
.field input{width:100%;min-width:0;background:transparent;border:0;color:var(--ce8ecef);font:inherit;font-size:20px;font-variant-numeric:tabular-nums}
.field span{color:var(--c8d98a3);font-size:14px}
.check{display:flex;align-items:center;gap:12px;min-height:44px;font-size:15px;cursor:pointer}
.check input{width:20px;height:20px;margin:0}
.hint{font-size:13px;line-height:1.5;color:var(--c8d98a3)}
.block{border:1px solid var(--c262d34);border-radius:18px;padding:18px;display:flex;flex-direction:column;gap:14px}
.center{display:flex;flex-direction:column;align-items:center;gap:18px;padding:24px 0 8px;text-align:center}
.center .ico{width:72px;height:72px;border-radius:22px}
.center h1{font-size:26px;line-height:1.25}
.center p{font-size:15px;line-height:1.5;color:var(--c9aa5af)}
ol{margin:0;padding:0;list-style:none;display:flex;flex-direction:column;gap:12px}
li{display:flex;gap:14px;background:var(--c171c21);border:1px solid var(--c262d34);border-radius:16px;padding:16px}
li>b{flex:none;width:28px;height:28px;border-radius:50%;background:var(--c2b333b);font-size:14px;display:flex;align-items:center;justify-content:center}
li>b.one{background:var(--ce8ecef);color:var(--c0f1215)}
li div{display:flex;flex-direction:column;gap:6px}li div strong{font-size:16px}li div span{font-size:14px;line-height:1.5;color:var(--c9aa5af)}
.code{background:var(--c0f1215);border:1px solid var(--c2e363e);border-radius:10px;padding:8px 10px;display:flex;flex-direction:column;gap:2px}
.code small{font-size:11px;color:var(--c8d98a3);text-transform:uppercase;letter-spacing:.06em}
.code code{font-size:14px;font-family:ui-monospace,'Cascadia Mono',Consolas,monospace}
)CSS";

// line icons (stroke), with no color of their own: they inherit currentColor or carry theirs
static const char ICON_COLD[] PROGMEM =
    "<svg aria-hidden=\"true\" width=\"20\" height=\"20\" viewBox=\"0 0 24 24\" fill=\"none\" style=\"stroke:var(--c7fc0ff)\" "
    "stroke-width=\"1.8\" stroke-linecap=\"round\"><path d=\"M12 2v20M4.5 6.5l15 11M19.5 6.5l-15 11M9.5 3.5 12 6l2.5-2.5"
    "M9.5 20.5 12 18l2.5 2.5\"/></svg>";
static const char ICON_HOT[] PROGMEM =
    "<svg aria-hidden=\"true\" width=\"20\" height=\"20\" viewBox=\"0 0 24 24\" fill=\"none\" style=\"stroke:var(--cffb57a)\" "
    "stroke-width=\"1.8\" stroke-linecap=\"round\" stroke-linejoin=\"round\"><path d=\"M12 22c4 0 7-2.7 7-6.6 0-3.2-2-5.4"
    "-3.6-7.4-.6 1.6-1.6 2.6-2.9 3C13 7.5 11.4 4.4 9 2c.2 3.2-1.3 5.3-2.8 7.2C5 10.8 5 12.6 5 15.4 5 19.3 8 22 12 22Z\"/>"
    "</svg>";
static const char ICON_WIFI_PATH[] PROGMEM =
    "viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\" stroke-linecap=\"round\"><path d=\"M2 "
    "8.5a15 15 0 0 1 20 0M5.5 12a10 10 0 0 1 13 0M9 15.5a5 5 0 0 1 6 0\"/><circle cx=\"12\" cy=\"19\" r=\"1\"/></svg>";
static const char ICON_SETTINGS[] PROGMEM =
    "<svg aria-hidden=\"true\" width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" "
    "stroke-width=\"2\" stroke-linecap=\"round\"><path d=\"M4 7h10M18 7h2M4 17h4M12 17h8\"/><circle cx=\"16\" cy=\"7\" "
    "r=\"2\"/><circle cx=\"10\" cy=\"17\" r=\"2\"/></svg>";
static const char ICON_BACK[] PROGMEM =
    "<svg aria-hidden=\"true\" width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" "
    "stroke-width=\"2\" stroke-linecap=\"round\" stroke-linejoin=\"round\"><path d=\"M15 6l-6 6 6 6\"/></svg>";
static const char ICON_OK[] PROGMEM =
    "<svg aria-hidden=\"true\" width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" "
    "stroke-width=\"2\" stroke-linecap=\"round\" stroke-linejoin=\"round\"><path d=\"M5 12.5l4.5 4.5L19 7.5\"/></svg>";
static const char ICON_ERROR[] PROGMEM =
    "<svg aria-hidden=\"true\" width=\"18\" height=\"18\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" "
    "stroke-width=\"2\" stroke-linecap=\"round\"><circle cx=\"12\" cy=\"12\" r=\"9\"/><path d=\"M12 7.5v5.5M12 16.5v.5\"/>"
    "</svg>";

// Starts a page in the language picked for this request (page_lang_pick).
static void page_begin(Page& o, PGM_P title, bool refresh) {
    o.addf_P(PSTR("<!doctype html><html lang=\"%s\"><head><meta charset=\"utf-8\">"
                  "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                  "<meta name=\"color-scheme\" content=\"dark light\">"),
             page_lang == Lang::pt ? "pt-BR" : "en");
    if (refresh) o.add_P(PSTR("<meta http-equiv=\"refresh\" content=\"5\">"));
    o.add_P(PSTR("<title>"));
    o.add_P(title);
    o.add_P(PSTR("</title><style>"));
    o.add_P(CSS);
    o.add_P(PSTR("</style></head><body><main>"));
}

static void page_end(Page& o) {
    o.add_P(PSTR("</main></body></html>"));
    o.end();
}

static void wifi_icon(Page& o, uint8_t size, const char* color) {
    o.addf_P(PSTR("<svg aria-hidden=\"true\" width=\"%u\" height=\"%u\" style=\"color:%s\" "), size, size, color);
    o.add_P(ICON_WIFI_PATH);
}

// 24.4 (24,4 in Portuguese); "whole" drops the ".0" (the ruler's labels)
static String deg_text(float v, bool whole = false) {
    char t[16];
    if (whole && v == floorf(v)) {
        snprintf(t, sizeof(t), "%.0f", v);
    } else {
        snprintf(t, sizeof(t), "%.1f", v);
    }
    if (page_lang == Lang::pt) {
        for (char* p = t; *p; p++) {
            if (*p == '.') *p = ',';
        }
    }
    return t;
}

static String uptime_text() {
    uint32_t m = millis() / 60000;
    char t[24];
    if (m < 1) {
        snprintf_P(t, sizeof(t), TR("just now", "agora"));
    } else if (m < 60) {
        snprintf(t, sizeof(t), "%lu min", (unsigned long)m);
    } else if (m < 1440) {
        snprintf(t, sizeof(t), "%lu h %lu min", (unsigned long)(m / 60), (unsigned long)(m % 60));
    } else {
        snprintf(t, sizeof(t), "%lu d %lu h", (unsigned long)(m / 1440), (unsigned long)(m / 60 % 24));
    }
    return t;
}

static bool temperature_ok() {
    return !sensor_failed && !isnan(temperature);
}

// The record for the "temperature" table (every 5 min, cloud.cpp). The time is the clock's, in
// UTC; before 2026-01-01 the clock has not been set yet (the board boots in 1970) and the record
// is skipped.
bool heatlatch_record_json(char* body, size_t cap) {
#ifdef RECORD_TEST_WITHOUT_SENSOR
    // bench test build only (no sensor): records -127, the DS18B20's "no sensor", to exercise the path
    const float value = temperature_ok() ? temperature : -127.0f;
#else
    if (!temperature_ok()) return false;
    const float value = temperature;
#endif
    const time_t now = time(nullptr);
    if (now < 1767225600) return false;
    struct tm u;
    gmtime_r(&now, &u);
    int n = snprintf(body, cap,
                     "{\"value\":%.2f,\"time\":{\"$date\":\"%04d-%02d-%02dT%02d:%02d:%02dZ\"},"
                     "\"heating\":%s,\"cooling\":%s}",
                     value, u.tm_year + 1900, u.tm_mon + 1, u.tm_mday, u.tm_hour, u.tm_min, u.tm_sec,
                     relays[1].state.on ? "true" : "false", relays[0].state.on ? "true" : "false");
    return n > 0 && (size_t)n < cap;
}

// The sentence under the temperature, and its color.
static void summary(char* text, size_t cap, const char*& color) {
    color = "var(--c9aa5af)";
    if (sensor_failed) {
        color = "var(--cf2a3a3)";
        snprintf_P(text, cap, TR("No sensor reading", "Sem leitura do sensor"));
    } else if (isnan(temperature)) {
        snprintf_P(text, cap, TR("Reading the sensor…", "Lendo o sensor…"));
    } else if (relays[0].state.on) {
        color = "var(--c7fc0ff)";
        snprintf_P(text, cap, TR("Cooling down to %s °C", "Esfriando até %s °C"), deg_text(config.cool.off_at).c_str());
    } else if (relays[1].state.on) {
        color = "var(--cffb57a)";
        snprintf_P(text, cap, TR("Heating up to %s °C", "Aquecendo até %s °C"), deg_text(config.heat.off_at).c_str());
    } else if (!config.cool.enabled && !config.heat.enabled) {
        snprintf_P(text, cap, TR("Both controls are disabled", "Os dois controles estão desativados"));
    } else {
        snprintf_P(text, cap, TR("Between the bands: nothing on", "Entre as faixas: nada ligado"));
    }
}

// The ruler: the heating band (orange), the cooling band (blue) and the temperature. The card
// carries the sensor's state at the top; with no control enabled, it shows only that.
static void ruler(Page& o) {
    const Control& c = config.cool;
    const Control& h = config.heat;
    o.add_P(PSTR("<section class=\"card ruler\" aria-label=\""));
    o.add_P(TR("Relay bands", "Faixas dos relés"));
    o.addf_P(PSTR("\"><div class=\"sensor\"><span class=\"chip\"><span class=\"dot\" style=\"background:%s\"></span>"),
             sensor_failed ? "var(--cf07a7a)" : isnan(temperature) ? "var(--c8d98a3)" : "var(--c5bd28c)");
    o.add_P(sensor_failed ? TR("no sensor", "sem sensor")
                          : isnan(temperature) ? TR("reading", "lendo") : TR("sensor ok", "sensor ok"));
    o.add_P(PSTR("</span></div>"));
    if (!c.enabled && !h.enabled) {
        o.add_P(PSTR("</section>"));
        return;
    }
    float lo = 1e9f, hi = -1e9f;
    float marks[4];
    uint8_t n = 0;
    auto include = [&](float v) {
        lo = fminf(lo, v);
        hi = fmaxf(hi, v);
        marks[n++] = v;
    };
    if (h.enabled) {
        include(h.on_at);
        include(h.off_at);
    }
    if (c.enabled) {
        include(c.off_at);
        include(c.on_at);
    }
    if (temperature_ok()) {
        lo = fminf(lo, temperature);
        hi = fmaxf(hi, temperature);
    }
    lo = floorf((lo - 2.5f) / 5.0f) * 5.0f;
    hi = ceilf((hi + 2.5f) / 5.0f) * 5.0f;
    auto pos = [&](float v) { return (v - lo) / (hi - lo) * 100.0f; };

    o.add_P(PSTR("<div class=\"track\"><div class=\"bg\"></div>"));
    if (h.enabled) {
        o.addf_P(PSTR("<div style=\"left:%.1f%%;width:%.1f%%;background:var(--cffa95e);opacity:.55\"></div>"),
                 pos(h.on_at), pos(h.off_at) - pos(h.on_at));
    }
    if (c.enabled) {
        o.addf_P(PSTR("<div style=\"left:%.1f%%;width:%.1f%%;background:var(--c4c9bf0);opacity:.6\"></div>"),
                 pos(c.off_at), pos(c.on_at) - pos(c.off_at));
    }
    if (temperature_ok()) o.addf_P(PSTR("<div class=\"mark\" style=\"left:%.1f%%\"></div>"), pos(temperature));
    o.add_P(PSTR("</div><div class=\"scale\">"));
    // labels: the two ends and the edges of the bands, without overlapping (8 % apart)
    for (uint8_t i = 1; i < n; i++) {
        for (uint8_t j = i; j > 0 && marks[j] < marks[j - 1]; j--) {
            float t = marks[j];
            marks[j] = marks[j - 1];
            marks[j - 1] = t;
        }
    }
    o.addf_P(PSTR("<span class=\"start\">%s°</span>"), deg_text(lo, true).c_str());
    float last = 0.0f;
    for (uint8_t i = 0; i < n; i++) {
        float p = pos(marks[i]);
        if (p - last < 8.0f || 100.0f - p < 8.0f) continue;
        o.addf_P(PSTR("<span style=\"left:%.1f%%\">%s°</span>"), p, deg_text(marks[i], true).c_str());
        last = p;
    }
    o.addf_P(PSTR("<span class=\"end\">%s°</span></div><div class=\"legend\">"), deg_text(hi, true).c_str());
    if (h.enabled) {
        o.add_P(PSTR("<span><i style=\"background:var(--cffa95e)\"></i>"));
        o.addf_P(TR("heats up to %s°", "aquece até %s°"), deg_text(h.off_at, true).c_str());
        o.add_P(PSTR("</span>"));
    }
    if (c.enabled) {
        o.add_P(PSTR("<span><i style=\"background:var(--c4c9bf0)\"></i>"));
        o.addf_P(TR("cools from %s°", "esfria a partir de %s°"), deg_text(c.on_at, true).c_str());
        o.add_P(PSTR("</span>"));
    }
    o.add_P(PSTR("</div></section>"));
}

static PGM_P control_title(bool cold) {
    return cold ? TR("Cool", "Esfriar") : TR("Heat", "Aquecer");
}

// One card per ENABLED control; a disabled one only shows up in /config.
static void relay_card(Page& o, uint8_t i) {
    const Control& c = control_of(i);
    if (!c.enabled) return;
    const bool cold = i == 0;
    const char* status = relay_status(i);
    const char* border = "";
    const char* pill = "";
    PGM_P label = TR("Off", "Desligado");
    char note[96];
    if (strcmp(status, "on") == 0) {
        border = cold ? " on-c" : " on-h";
        pill = cold ? " on-c" : " on-h";
        label = TR("On", "Ligado");
        snprintf_P(note, sizeof(note),
                   cold ? TR("Cooling down to %s °C", "Esfriando até %s °C")
                        : TR("Heating up to %s °C", "Aquecendo até %s °C"),
                   deg_text(c.off_at).c_str());
    } else if (strcmp(status, "waiting") == 0) {
        label = TR("Waiting", "Aguardando");
        uint32_t wait = relay_wait_s(i);
        if (relays[1 - i].state.on) {
            snprintf_P(note, sizeof(note),
                       TR("Waiting for the other relay to turn off", "Aguardando o outro relé desligar"));
        } else if (wait > 0) {
            snprintf_P(note, sizeof(note),
                       TR("Turns on in %lu s (minimum off time)", "Liga em %lu s (espera para religar)"),
                       (unsigned long)wait);
        } else {
            snprintf_P(note, sizeof(note), TR("Turning on…", "Ligando…"));
        }
    } else {
        snprintf_P(note, sizeof(note), TR("Minimum off time of %u s", "Espera de %u s para religar"), c.min_off_s);
    }
    o.addf_P(PSTR("<article class=\"card%s\"><div class=\"head\"><div class=\"ident\"><span class=\"ico %s\">"), border,
             cold ? "c" : "h");
    o.add_P(cold ? ICON_COLD : ICON_HOT);
    o.add_P(PSTR("</span><div class=\"name\"><b>"));
    o.add_P(control_title(cold));
    o.add_P(PSTR("</b><small>"));
    o.addf_P(TR("Relay %u", "Relé %u"), i + 1);
    o.addf_P(PSTR("</small></div></div><span class=\"pill%s\">"), pill);
    o.add_P(label);
    o.add_P(PSTR("</span></div><div class=\"two\"><div class=\"val\"><span>"));
    o.add_P(TR("Turns on at", "Liga em"));
    o.addf_P(PSTR("</span><b>%s °C</b></div><div class=\"val\"><span>"), deg_text(c.on_at).c_str());
    o.add_P(TR("Turns off at", "Desliga em"));
    o.addf_P(PSTR("</span><b>%s °C</b></div></div><span class=\"note\">%s</span></article>"),
             deg_text(c.off_at).c_str(), note);
}

// GET /: the dashboard, reloading every 5 s.
static void http_dashboard() {
    page_lang_pick();
    Page o("text/html; charset=utf-8");
    page_begin(o, PSTR("HeatLatch"), true);

    char sentence[80];
    const char* color;
    summary(sentence, sizeof(sentence), color);
    // the settings icon in the right corner, level with the °C
    o.add_P(PSTR("<section class=\"temp\" aria-label=\""));
    o.add_P(TR("Water temperature", "Temperatura da água"));
    o.add_P(PSTR("\"><a class=\"gear\" href=\"/config\" aria-label=\""));
    o.add_P(TR("Settings", "Configurar"));
    o.add_P(PSTR("\" title=\""));
    o.add_P(TR("Settings", "Configurar"));
    o.add_P(PSTR("\">"));
    o.add_P(ICON_SETTINGS);
    o.addf_P(PSTR("</a><div class=\"num\"><b>%s</b>"
                  "<i>°C</i></div><span class=\"summary\" style=\"color:%s\">%s</span></section>"),
             temperature_ok() ? deg_text(temperature).c_str() : "--", color, sentence);

    ruler(o);
    o.add_P(PSTR("<section class=\"list\" aria-label=\""));
    o.add_P(TR("Relays", "Relés"));
    o.add_P(PSTR("\">"));
    relay_card(o, 0);
    relay_card(o, 1);
    o.add_P(PSTR("</section><section class=\"card info\" aria-label=\""));
    o.add_P(TR("Board", "Placa"));
    o.add_P(PSTR("\"><div class=\"foot\"><span>"));
    wifi_icon(o, 14, "var(--c8d98a3)");
    if (wifi_connected) {
        // the IP opens the board's page in a new tab
        String ip = WiFi.localIP().toString();
        o.addf_P(PSTR("%s · %d dBm · <a href=\"http://%s/\" target=\"_blank\" rel=\"noopener\">%s</a>"),
                 html_escape(wifi_saved_network()).c_str(), WiFi.RSSI(), ip.c_str(), ip.c_str());
    } else {
        o.add_P(TR("no network", "sem rede"));
    }
    o.add_P(PSTR("</span><span>"));
    o.addf_P(TR("up for %s", "ligado há %s"), uptime_text().c_str());
    o.add_P(PSTR("</span></div><div class=\"foot\"><span>"));
    o.add_P(TR("last reset: ", "último reinício: "));
    o.addf_P(PSTR("%s%s%s%s</span><span>"), html_escape(reset_reason).c_str(), reset_detail[0] ? " (" : "",
             reset_detail, reset_detail[0] ? ")" : "");
    String kb(ESP.getFreeHeap() / 1024.0f, 1);
    if (page_lang == Lang::pt) kb.replace('.', ',');
    o.addf_P(TR("free memory %s KB", "memória livre %s KB"), kb.c_str());
    o.add_P(PSTR("</span></div></section>"));
    page_end(o);
}

static PGM_P reject_html(const String& r) {
    if (r == "cool_range")
        return TR("Not saved: for cooling, each temperature goes from 0 to 100 °C, 0.2 to 10 °C apart.",
                  "Não salvou: no esfriar, cada temperatura vai de 0 a 100 °C, com 0,2 a 10 °C entre elas.");
    if (r == "cool_order")
        return TR("Not saved: for cooling, “turns on at” must be higher than “turns off at”.",
                  "Não salvou: no esfriar, o “liga em” tem de ser maior que o “desliga em”.");
    if (r == "heat_range")
        return TR("Not saved: for heating, each temperature goes from 0 to 100 °C, 0.2 to 10 °C apart.",
                  "Não salvou: no aquecer, cada temperatura vai de 0 a 100 °C, com 0,2 a 10 °C entre elas.");
    if (r == "heat_order")
        return TR("Not saved: for heating, “turns on at” must be lower than “turns off at”.",
                  "Não salvou: no aquecer, o “liga em” tem de ser menor que o “desliga em”.");
    if (r == "min_off")
        return TR("Not saved: the minimum off time goes from 0 to 3600 s.",
                  "Não salvou: a espera para religar vai de 0 a 3600 s.");
    if (r == "overlap")
        return TR("Not saved: heating must turn off no higher than the temperature where cooling turns off. "
                  "Otherwise the two fight each other.",
                  "Não salvou: o aquecer tem de desligar até a temperatura em que o esfriar desliga. "
                  "Senão os dois brigam.");
    if (r == "both_on_fault")
        return TR("Not saved: only one of the two may turn on if the sensor fails.",
                  "Não salvou: só um dos dois pode ligar se o sensor falhar.");
    if (r == "number") return TR("Not saved: some field is not a number.", "Não salvou: algum campo não é número.");
    return nullptr;
}

// A number field of the settings form.
static void number_field(Page& o, PGM_P label, const char* prefix, const char* name, const char* value,
                         const char* step, uint16_t max, PGM_P unit) {
    o.add_P(PSTR("<label class=\"field-label\">"));
    o.add_P(label);
    o.addf_P(PSTR("<span class=\"field\"><input type=\"number\" name=\"%s_%s\" value=\"%s\" step=\"%s\" min=\"0\" "
                  "max=\"%u\" required><span>"),
             prefix, name, value, step, max);
    o.add_P(unit);
    o.add_P(PSTR("</span></span></label>"));
}

// The fields of one control; prefix "c" (cool) or "h" (heat).
static void config_fields(Page& o, uint8_t i) {
    const Control& c = control_of(i);
    const bool cold = i == 0;
    const char* p = cold ? "c" : "h";
    char value[16];
    o.add_P(PSTR("<fieldset><legend class=\"sr\">"));
    o.add_P(control_title(cold));
    o.add_P(PSTR(", "));
    o.addf_P(TR("relay %u", "relé %u"), i + 1);
    o.addf_P(PSTR("</legend><div class=\"head\"><div class=\"ident\"><span class=\"ico %s\">"), p);
    o.add_P(cold ? ICON_COLD : ICON_HOT);
    o.add_P(PSTR("</span><div class=\"name\"><b>"));
    o.add_P(control_title(cold));
    o.add_P(PSTR("</b><small>"));
    o.addf_P(TR("Relay %u", "Relé %u"), i + 1);
    o.add_P(PSTR(" · "));
    o.add_P(cold ? TR("turns on when warm", "liga com calor") : TR("turns on when cold", "liga com frio"));
    o.add_P(PSTR("</small></div></div><label class=\"toggle\">"));
    o.add_P(TR("enabled", "ativo"));
    o.addf_P(PSTR(" <input class=\"switch %s\" type=\"checkbox\" name=\"%s_enabled\" value=\"1\"%s></label></div>"
                  "<div class=\"two\">"),
             p, p, c.enabled ? " checked" : "");
    snprintf(value, sizeof(value), "%.1f", c.on_at);
    number_field(o, TR("Turns on at", "Liga em"), p, "on", value, "0.1", 100, PSTR("°C"));
    snprintf(value, sizeof(value), "%.1f", c.off_at);
    number_field(o, TR("Turns off at", "Desliga em"), p, "off", value, "0.1", 100, PSTR("°C"));
    o.add_P(PSTR("</div>"));
    snprintf(value, sizeof(value), "%u", c.min_off_s);
    number_field(o, TR("Minimum off time", "Espera mínima para religar"), p, "min_off", value, "1", 3600,
                 TR("seconds", "segundos"));
    o.addf_P(PSTR("<label class=\"check\"><input type=\"checkbox\" name=\"%s_fail\" value=\"1\" "
                  "style=\"accent-color:%s\"%s>"),
             p, cold ? "var(--c4c9bf0)" : "var(--ce8873d)", c.on_if_sensor_fails ? " checked" : "");
    o.add_P(TR("Turn on if the sensor fails", "Ligar se o sensor falhar"));
    o.add_P(PSTR("</label><p class=\"hint\">"));
    if (cold) {
        o.add_P(TR("Turns on when the water reaches “turns on at” and off when it drops to “turns off at”. "
                   "The minimum off time protects a compressor or a pump.",
                   "Liga quando a água chega ao “liga em” e desliga quando cai até o “desliga em”. A espera "
                   "protege compressor ou bomba."));
    } else {
        o.add_P(TR("Turns on when the water drops to “turns on at” and off when it rises to “turns off at”. "
                   "It must turn off no higher than where cooling turns off, so the two are never on together.",
                   "Liga quando a água cai ao “liga em” e desliga quando sobe até o “desliga em”. Precisa "
                   "desligar até onde o esfriar desliga, para os dois nunca ligarem juntos."));
    }
    o.add_P(PSTR("</p></fieldset>"));
}

// GET /config: the two controls and the network. It does not reload by itself (so as not to wipe
// what is being typed).
static void http_config() {
    page_lang_pick();
    String r = server.arg("r");
    Page o("text/html; charset=utf-8");
    page_begin(o, TR("HeatLatch settings", "Configurar o HeatLatch"), false);
    o.add_P(PSTR("<header class=\"stack\" style=\"gap:14px\"><a class=\"back\" href=\"/\">"));
    o.add_P(ICON_BACK);
    o.add_P(TR("Dashboard", "Painel"));
    o.add_P(PSTR("</a><h1>"));
    o.add_P(TR("Settings", "Configurar"));
    o.add_P(PSTR("</h1></header>"));
    if (r == "ok") {
        o.add_P(PSTR("<div class=\"notice ok\" role=\"status\">"));
        o.add_P(ICON_OK);
        o.add_P(PSTR("<span>"));
        o.add_P(TR("Settings saved. They go to the board's memory in 5 s.",
                   "Configuração salva. Vai para a memória da placa em 5 s."));
        o.add_P(PSTR("</span></div>"));
    } else if (PGM_P error = reject_html(r)) {
        o.add_P(PSTR("<div class=\"notice err\" role=\"alert\">"));
        o.add_P(ICON_ERROR);
        o.add_P(PSTR("<span>"));
        o.add_P(error);
        o.add_P(PSTR("</span></div>"));
    }
    o.add_P(PSTR("<form method=\"post\" action=\"/settings\">"));
    config_fields(o, 0);
    config_fields(o, 1);
    o.add_P(PSTR("<button class=\"btn\" type=\"submit\">"));
    o.add_P(TR("Save", "Salvar"));
    o.add_P(PSTR("</button></form><section class=\"block\" aria-label=\"Wi-Fi\"><div class=\"ident\">"
                 "<span class=\"ico\">"));
    wifi_icon(o, 20, "var(--cc3cbd2)");
    o.addf_P(PSTR("</span><div class=\"name\"><b>Wi-Fi</b><small style=\"font-size:13px;color:var(--c9aa5af)\">%s"),
             html_escape(wifi_saved_network()).c_str());
    if (wifi_connected) {
        o.addf_P(PSTR(" · %d dBm · %s"), WiFi.RSSI(), WiFi.localIP().toString().c_str());
    }
    o.add_P(PSTR("</small></div></div><form method=\"post\" action=\"/portal\"><button class=\"btn2\" "
                 "type=\"submit\">"));
    o.add_P(TR("Change Wi-Fi network", "Trocar rede Wi-Fi"));
    o.add_P(PSTR("</button></form><p class=\"hint\">"));
    o.addf_P(TR("Opens the Wi-Fi setup for 3 min, right here and on the network %s (password %s). The thermostat "
                "keeps working.",
                "Abre a configuração do Wi-Fi por 3 min, aqui mesmo e na rede %s (senha %s). O termostato continua "
                "funcionando."),
             NETWORK_NAME, PORTAL_PASSWORD);
    o.add_P(PSTR("</p></section>"));
    page_end(o);
}

static void http_redirect(const String& target) {
    server.sendHeader("Location", target);
    server.send(303, "text/plain; charset=utf-8", "");
}

// The form's fields (settings.h); an unticked checkbox is not in the POST.
class FormReader final : public FieldReader {
public:
    bool checked(const char* name) override { return server.hasArg(name); }
    void text(const char* name, const char*& s, size_t& n) override {
        value_ = server.arg(name);
        s = value_.c_str();
        n = value_.length();
    }

private:
    String value_;
};

// POST /settings: both controls at once; the same validation as the serial console and the button.
static void http_settings() {
    FormReader fields;
    Config updated;
    if (!config_from_fields(config, fields, updated)) {
        http_redirect("/config?r=number");
        return;
    }
    const char* r = reject_code(config_apply(updated, "browser"));
    // saved: back to the dashboard; rejected: stays in /config with the reason
    http_redirect(strcmp(r, "ok") == 0 ? String("/") : String("/config?r=") + r);
}

// The settings that come from the cloud: the same fields as POST /settings, as JSON (JsonReader),
// through the same config_from_fields and the same config_apply (which validates). Returns the
// /config?r= code ("ok", the rejection, "number"), or "invalid" when the text is not the expected
// object.
const char* heatlatch_apply_settings(const char* json, size_t n) {
    Config updated;
    const char* r = config_from_json(config, json, n, updated);
    if (strcmp(r, "ok") != 0) return r;
    return reject_code(config_apply(updated, "cloud"));
}

// POST /portal: replies first; the portal opens in the loop right after (it takes over port 80).
static void http_portal() {
    page_lang_pick();
    Page o("text/html; charset=utf-8");
    page_begin(o, TR("Opening Wi-Fi setup", "Abrindo o Wi-Fi"), false);
    o.add_P(PSTR("<a class=\"back\" href=\"/config\">"));
    o.add_P(ICON_BACK);
    o.add_P(TR("Settings", "Configurar"));
    o.add_P(PSTR("</a><div class=\"center\"><span class=\"ico c\">"));
    wifi_icon(o, 36, "var(--c7fc0ff)");
    o.add_P(PSTR("</span><h1>"));
    o.add_P(TR("Opening the Wi-Fi setup", "Abrindo a configuração do Wi-Fi"));
    o.add_P(PSTR("</h1><p>"));
    o.add_P(TR("The thermostat keeps controlling the water meanwhile.",
               "O termostato continua controlando a água enquanto isso."));
    o.add_P(PSTR("</p></div><ol><li><b class=\"one\">1</b><div><strong>"));
    o.add_P(TR("Reload this page", "Recarregue esta página"));
    o.add_P(PSTR("</strong><span>"));
    o.add_P(TR("In a few seconds it becomes the Wi-Fi setup, at this same address.",
               "Em alguns segundos ela vira a configuração do Wi-Fi, neste mesmo endereço."));
    o.add_P(PSTR("</span></div></li><li><b>2</b><div><strong>"));
    o.add_P(TR("Or through the board's own network", "Ou pela rede da placa"));
    o.add_P(PSTR("</strong><span>"));
    o.add_P(TR("Connect your phone to this network and open 192.168.4.1:",
               "Conecte o celular nesta rede e abra 192.168.4.1:"));
    o.add_P(PSTR("</span><div class=\"two\" style=\"gap:8px\"><div class=\"code\"><small>"));
    o.add_P(TR("Network", "Rede"));
    o.addf_P(PSTR("</small><code>%s</code></div><div class=\"code\"><small>"), NETWORK_NAME);
    o.add_P(TR("Password", "Senha"));
    o.addf_P(PSTR("</small><code>%s</code></div></div></div></li><li><b>3</b><div><strong>"), PORTAL_PASSWORD);
    o.add_P(TR("It closes by itself in 3 min", "Fecha sozinha em 3 min"));
    o.add_P(PSTR("</strong><span>"));
    o.add_P(TR("If nobody uses it, the thermostat's dashboard is back at this address.",
               "Se ninguém usar, o painel do termostato volta neste endereço."));
    o.add_P(PSTR("</span></div></li></ol><a class=\"btn\" href=\"/\">"));
    o.add_P(TR("Reload", "Recarregar"));
    o.add_P(PSTR("</a>"));
    page_end(o);
    portal_requested_at = millis() | 1;  // 0 = no request
}

static void http_not_found() {
    server.send(404, "text/plain; charset=utf-8", "routes: /, /state and /config\n");
}

// --- Wi-Fi ---

// Port 80 belongs to the portal while it is open; the thermostat's pages are back when it closes.
static void server_run(bool run) {
    if (run == server_running) return;
    server_running = run;
    if (run) {
        server.begin();
    } else {
        server.stop();
    }
}

// Opens the portal without blocking the loop: the thermostat keeps controlling the relays.
// With no saved network the portal stays open until someone picks one; with a network, it closes
// after PORTAL_TIMEOUT_S (or after the phone leaves it) and the board tries the network again.
static void portal_start(const char* reason) {
    if (portal_open) return;
    bool has_network = wifi_saved_network().length() > 0;
    wm.setConfigPortalTimeout(has_network ? PORTAL_TIMEOUT_S : 0);
    server_run(false);
    cloud_pause("wifi portal");  // back when the portal closes, with the network up
    wm.startConfigPortal(NETWORK_NAME, PORTAL_PASSWORD);
    portal_open = wm.getConfigPortalActive();
    if (!portal_open) {
        Serial.println("ERROR: the wifi portal did not open");
        server_run(true);
        return;
    }
    Serial.printf("wifi portal open (%s): connect a phone to the network \"%s\", password \"%s\", and open "
                  "http://%s/%s\n",
                  reason, NETWORK_NAME, PORTAL_PASSWORD, WiFi.softAPIP().toString().c_str(),
                  has_network ? " (it closes by itself in 3 min)" : "");
}

static void wifi_begin() {
    wm.setDebugOutput(false);
    wm.setHostname(NETWORK_NAME);
    wm.setConfigPortalBlocking(false);
    wm.setConnectTimeout(WIFI_CONNECT_S);
    wm.setSaveConnectTimeout(WIFI_CONNECT_S);
    wm.setAPClientCheck(true);  // with a phone on the portal, it does not close on the timeout

    WiFi.persistent(true);  // the network picked in the portal is kept in flash
    WiFi.mode(WIFI_STA);
    WiFi.hostname(NETWORK_NAME);
    WiFi.setAutoReconnect(true);
    no_network_since = millis();

#ifdef WIFI_SSID
    if (wifi_saved_network().length() == 0) {
        Serial.printf("wifi: no saved network; using the one from secrets.h (%s)\n", WIFI_SSID);
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
        return;
    }
#endif
    if (wifi_saved_network().length() == 0) {
        portal_start("no saved network");
        return;
    }
    Serial.printf("wifi: connecting to %s\n", wifi_saved_network().c_str());
    WiFi.begin();
}

// The core reconnects by itself (setAutoReconnect); here the change is logged and, with no network
// for WIFI_PORTAL_AFTER_MS, the portal opens.
static void wifi_update(uint32_t now) {
    wm.process();
    if (portal_open && !wm.getConfigPortalActive()) {
        portal_open = false;
        no_network_since = now;
        server_run(true);
        Serial.println("wifi portal closed");
        if (WiFi.status() != WL_CONNECTED && wifi_saved_network().length() > 0) {
            Serial.printf("wifi: connecting to %s\n", wifi_saved_network().c_str());
            WiFi.begin();
        }
    }

    bool connected_now = WiFi.status() == WL_CONNECTED;
    if (connected_now) no_network_since = now;
    if (connected_now != wifi_connected) {
        wifi_connected = connected_now;
        if (wifi_connected) {
            Serial.printf("wifi connected to %s: http://%s/ (rssi %d dBm)\n", wifi_saved_network().c_str(),
                          WiFi.localIP().toString().c_str(), WiFi.RSSI());
            if (!mdns_started) {
                mdns_started = MDNS.begin(NETWORK_NAME);
                if (mdns_started) {
                    MDNS.addService("http", "tcp", HTTP_PORT);
                    Serial.printf("mdns: http://%s.local/\n", NETWORK_NAME);
                } else {
                    Serial.println("ERROR: mdns did not start");
                }
            }
        } else {
            Serial.println("wifi lost; the core tries to reconnect");
        }
    }

    if (!wifi_connected && !portal_open && now - no_network_since >= WIFI_PORTAL_AFTER_MS) {
        portal_start("no network for 90 s");
    }
}

// Blue LED: fast blink with the portal open; solid once the button has been held long enough to
// open the portal; slow blink while searching for the network; off when connected.
static void led_update(uint32_t now) {
    bool lit;
    if (button_down && now - button_pressed_at >= PRESS_PORTAL_MS) {
        lit = true;
    } else if (portal_open) {
        lit = (now / 250) % 2;
    } else if (!wifi_connected) {
        lit = (now / 1000) % 2;
    } else {
        lit = false;
    }
    digitalWrite(LED_PIN, lit ? LOW : HIGH);
}

// --- Configuration ---

static void config_load() {
    EEPROM.begin(sizeof(Saved) + sizeof(SavedLang));
    Saved s;
    EEPROM.get(0, s);
    Config loaded = {s.cool, s.heat};
    if ((s.magic == SAVED_MAGIC || s.magic == SAVED_MAGIC_LEGACY) && config_validate(loaded) == Reject::none) {
        config = loaded;
        Serial.println("configuration read from flash");
    } else {
        Serial.println("no valid configuration in flash: using the factory one (both disabled)");
    }
    SavedLang l;
    EEPROM.get(sizeof(Saved), l);
    if (l.magic == SAVED_LANG_MAGIC && l.lang <= (uint8_t)Lang::pt) {
        owner_lang_known = true;
        owner_lang = (Lang)l.lang;
    }
}

static void config_save() {
    Saved s = {SAVED_MAGIC, config.cool, config.heat};
    EEPROM.put(0, s);
    if (EEPROM.commit()) {
        Serial.println("configuration saved");
    } else {
        Serial.println("ERROR: the configuration was not saved to flash");
    }
    config_dirty = false;
}

static void config_changed() {
    config_dirty = true;
    config_changed_at = millis();
    config_print();
}

// The language of the owner's ThingFace account, as the cloud sends it (cloud.cpp, from the loop);
// nullptr = the board has no owner, and the pages go back to the browser's language. Kept in flash,
// so the local pages still follow it with no cloud.
void heatlatch_owner_locale(const char* locale) {
    const bool known = locale != nullptr && locale[0] != '\0';
    const Lang lang = known ? lang_from_tag(locale) : Lang::en;
    if (known == owner_lang_known && lang == owner_lang) return;
    owner_lang_known = known;
    owner_lang = lang;
    SavedLang l = {known ? SAVED_LANG_MAGIC : 0, (uint8_t)lang};
    EEPROM.put(sizeof(Saved), l);
    Serial.printf("language of the pages: %s%s\n", known ? (lang == Lang::pt ? "pt" : "en") : "the browser's",
                  EEPROM.commit() ? "" : " (ERROR: not saved to flash)");
}

// Each relay takes its step (control.h): the other relay goes in as the interlock, so the two are
// never on together.
static void relays_update(uint32_t now) {
    bool changed = false;
    for (uint8_t i = 0; i < 2; i++) {
        Relay& r = relays[i];
        if (relay_step(r.state, control_of(i), temperature, sensor_failed, relays[1 - i].state.on, now)) {
            relay_apply(r.pin, r.state.on);
            changed = true;
        }
    }
    if (changed) status_print();
}

static void sensor_update(uint32_t now) {
    if (now - conversion_started < CONVERSION_MS) return;
    float t = sensors.getTempCByIndex(0);
    if (temperature_valid(t)) {
        temperature = t;
        sensor_failures = 0;
        if (sensor_failed) {
            sensor_failed = false;
            Serial.println("sensor ok");
        }
    } else if (sensor_failures < SENSOR_FAILURES_MAX && ++sensor_failures == SENSOR_FAILURES_MAX) {
        sensor_failed = true;
        Serial.printf("ERROR: no sensor reading (last %.2f); cool goes %s, heat goes %s\n", t,
                      config.cool.enabled && config.cool.on_if_sensor_fails ? "on" : "off",
                      config.heat.enabled && config.heat.on_if_sensor_fails ? "on" : "off");
    }
    sensors.requestTemperatures();
    conversion_started = now;
}

// On release: a short press raises the four temperatures by 0.5 C, a long one lowers them, a very
// long one (5 s, the LED lights up) opens the Wi-Fi portal.
static void button_update(uint32_t now) {
    bool raw = digitalRead(BUTTON_PIN) == LOW;
    if (raw != button_raw_before) {
        button_raw_before = raw;
        button_changed_at = now;
    }
    if (now - button_changed_at < BUTTON_DEBOUNCE_MS || raw == button_down) return;
    button_down = raw;
    if (button_down) {
        button_pressed_at = now;
        return;
    }
    Press press = press_classify(now - button_pressed_at);
    if (press == Press::portal) {
        portal_start("button");
        return;
    }
    Config updated = config_shift(config, press == Press::up ? BUTTON_STEP : -BUTTON_STEP);
    if (updated.cool.on_at == config.cool.on_at) {
        Serial.println("button: at the end of the scale, nothing changed");
        return;
    }
    config = updated;
    Serial.println("configuration changed (button)");
    config_changed();
}

// --- Serial console ---

static void help_print() {
    Serial.println("commands: status | config | wifi | portal | cloud | help");
    Serial.println("  cool|heat on <C> | off <C> | enabled yes|no | minoff <s> | fail on|off");
    Serial.println("  e.g.: cool on 28 / cool off 27 / cool enabled yes / heat minoff 10");
    Serial.println("  cool needs on > off; heat needs on < off; heat turns off no higher than where cool turns off");
    Serial.println("  portal: opens the portal's network to pick the Wi-Fi (so does holding FLASH for 5 s)");
}

static void wifi_print() {
    String network = wifi_saved_network();
    Serial.printf("wifi: saved network \"%s\", %s, portal %s, hostname %s\n", network.c_str(),
                  wifi_connected ? "connected" : "disconnected", portal_open ? "open" : "closed", NETWORK_NAME);
    if (wifi_connected) {
        Serial.printf("  ip %s, rssi %d dBm, channel %d, http://%s/ and http://%s.local/\n",
                      WiFi.localIP().toString().c_str(), WiFi.RSSI(), WiFi.channel(),
                      WiFi.localIP().toString().c_str(), NETWORK_NAME);
    }
}

// "cool on 28", "heat enabled yes", ...: changes one field of one control.
static void control_command(Control Config::*which, const String& field, const String& value) {
    Config updated = config;
    Control& c = updated.*which;
    bool ok;
    if (field == "on") {
        ok = read_number(value, c.on_at);
    } else if (field == "off") {
        ok = read_number(value, c.off_at);
    } else if (field == "minoff") {
        ok = read_seconds(value, c.min_off_s);
    } else if (field == "enabled") {
        ok = value == "yes" || value == "no";
        c.enabled = value == "yes";
    } else if (field == "fail") {
        ok = value == "on" || value == "off";
        c.on_if_sensor_fails = value == "on";
    } else {
        help_print();
        return;
    }
    if (!ok) {
        Serial.printf("rejected: \"%s\" is not a value for %s\n", value.c_str(), field.c_str());
        return;
    }
    config_apply(updated, "serial");
}

static void command_run(String line) {
    line.trim();
    line.toLowerCase();
    if (line.length() == 0) return;
    int space = line.indexOf(' ');
    String name = space < 0 ? line : line.substring(0, space);
    String rest = space < 0 ? String() : line.substring(space + 1);
    rest.trim();
    int space2 = rest.indexOf(' ');
    String field = space2 < 0 ? rest : rest.substring(0, space2);
    String value = space2 < 0 ? String() : rest.substring(space2 + 1);
    value.trim();

    if (name == "cool") {
        control_command(&Config::cool, field, value);
    } else if (name == "heat") {
        control_command(&Config::heat, field, value);
    } else if (name == "status") {
        status_print();
    } else if (name == "config") {
        config_print();
    } else if (name == "wifi") {
        wifi_print();
    } else if (name == "cloud") {
        cloud_print();
    } else if (name == "portal") {
        if (portal_open) {
            Serial.println("the portal is already open");
        } else {
            portal_start("serial");
        }
    } else {
        help_print();
    }
}

static void serial_update() {
    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\n' || c == '\r') {
            command_run(serial_line);
            serial_line = "";
        } else if (serial_line.length() < 60) {
            serial_line += c;
        }
    }
}

void setup() {
    // relays off before the pins become outputs: the pull-down on the base already holds them at boot
    relay_apply(RELAY1_PIN, false);
    relay_apply(RELAY2_PIN, false);
    pinMode(RELAY1_PIN, OUTPUT);
    pinMode(RELAY2_PIN, OUTPUT);
    relay_apply(RELAY1_PIN, false);
    relay_apply(RELAY2_PIN, false);
    pinMode(BUTTON_PIN, INPUT_PULLUP);
    digitalWrite(LED_PIN, HIGH);
    pinMode(LED_PIN, OUTPUT);

    Serial.begin(115200);
    Serial.println();
    Serial.println("heatlatch starting (cool on relay 1/GPIO13, heat on relay 2/GPIO12, sensor on GPIO5)");
    // Why it restarted: power, external reset, hardware/software watchdog or exception (with the
    // cause and the address, for addr2line with the firmware.elf).
    reset_reason = ESP.getResetReason();
    const rst_info* ri = ESP.getResetInfoPtr();
    if (ri->reason == REASON_EXCEPTION_RST || ri->reason == REASON_WDT_RST || ri->reason == REASON_SOFT_WDT_RST) {
        snprintf(reset_detail, sizeof(reset_detail), "exccause=%u epc1=0x%08x excvaddr=0x%08x",
                 (unsigned)ri->exccause, (unsigned)ri->epc1, (unsigned)ri->excvaddr);
    }
    Serial.printf("reset reason: %s (%s)\n", reset_reason.c_str(), ESP.getResetInfo().c_str());

    config_load();
    config_print();

    sensors.begin();
    sensors.setResolution(12);
    sensors.setWaitForConversion(false);
    Serial.printf("sensors on the bus: %u\n", sensors.getDeviceCount());
    sensors.requestTemperatures();
    conversion_started = millis();

    // Wi-Fi without blocking: the thermostat works with or without a network.
    server.collectHeaders("Accept-Language");  // the language of the pages, with no owner known (i18n.h)
    server.on("/", HTTP_GET, http_dashboard);
    server.on("/state", HTTP_GET, http_state);
    server.on("/config", HTTP_GET, http_config);
    server.on("/settings", HTTP_POST, http_settings);
    server.on("/portal", HTTP_POST, http_portal);
    server.onNotFound(http_not_found);
    wifi_begin();
    if (!portal_open) server_run(true);

    help_print();
    status_print();
}

void loop() {
    uint32_t now = millis();
    sensor_update(now);
    button_update(now);
    serial_update();
    relays_update(now);
    wifi_update(now);
    if (portal_requested_at != 0 && now - portal_requested_at >= 1000) {
        portal_requested_at = 0;
        portal_start("browser");
    }
    led_update(now);
    if (server_running) server.handleClient();
    if (mdns_started) MDNS.update();
    cloud_update(now, wifi_connected, portal_open);  // after the relays, at the end of the step

    // millis(), not `now`: a change in this pass (serial, HTTP, button) leaves config_changed_at
    // after `now`, and the subtraction would wrap around and save right away.
    if (config_dirty && millis() - config_changed_at >= SAVE_AFTER_MS) config_save();
    if (now - serial_status_at >= SERIAL_STATUS_MS) {
        serial_status_at = now;
        status_print();
    }
    delay(5);
}
