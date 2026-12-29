// HeatLatch: a general-purpose thermostat on its own board (../hardware): ESP-12F, a DS18B20 on GPIO5 and
// two independent controls - relay 1 (GPIO13) COOLS and relay 2 (GPIO12) HEATS, each with its own
// temperatures. There is no display: the state goes to the serial console and to the browser; the
// settings are changed in the browser (/config), on the serial console or with the FLASH button,
// and are kept in flash. The Wi-Fi comes from a browser over the cable (Improv Serial, cloud build) or
// from a portal (WiFiManager) the board opens with no network, to pick it from a phone. The board's two dry-contact inputs (J6) are not used by this firmware.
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
#ifdef HEATLATCH_CLOUD
#include <DevUIImprov.h>
#endif

#include "cloud.h"
#include "control.h"
#include "i18n.h"
#include "page_style.h"
#include "portal_password.h"
#include "serial_packet.h"
#include "settings.h"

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
static const uint16_t HTTP_PORT = 80;
static const uint32_t WIFI_REPAIR_AFTER_MS = 8000;   // no network for 8 s: wifi_limit_repair(), once per boot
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
// "HLPW": the password of the portal's network, one per board, right after the language.
static const uint32_t SAVED_PASSWORD_MAGIC = 0x484c5057;
struct SavedPassword {
    uint32_t magic;
    char password[PASSWORD_N + 1];
};
static const size_t PASSWORD_ADDRESS = sizeof(Saved) + sizeof(SavedLang);
static char portal_password[PASSWORD_N + 1] = "";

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
static uint8_t sensor_failures = 0;   // in a row
static uint32_t sensor_errors = 0;     // since the boot: tells a bad cable from a sensor that is gone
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
        case Reject::cool_range: return "cool: each temperature from -50 to 120, 0.2 to 10 apart";
        case Reject::cool_order: return "cool: 'on' must be higher than 'off'";
        case Reject::heat_range: return "heat: each temperature from -50 to 120, 0.2 to 10 apart";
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

// The state as JSON, for GET /state (the cloud gets the same state in binary: heatlatch_state_fill). With no valid reading,
// "temperature" is null and "sensor" says why ("reading" at boot, "fault" with no sensor).
// Returns the size, like snprintf.
static int state_json(char* body, size_t cap) {
    bool valid = !sensor_failed && !isnan(temperature);
    return snprintf(body, cap,
             "{\"temperature\":%s,\"sensor\":\"%s\",\"sensor_errors\":%lu,"
             "\"cool\":{\"enabled\":%s,\"on_at\":%.1f,\"off_at\":%.1f,\"min_off_s\":%u,\"on_if_sensor_fails\":%s,"
             "\"state\":\"%s\",\"relay\":%s,\"wait_s\":%lu},"
             "\"heat\":{\"enabled\":%s,\"on_at\":%.1f,\"off_at\":%.1f,\"min_off_s\":%u,\"on_if_sensor_fails\":%s,"
             "\"state\":\"%s\",\"relay\":%s,\"wait_s\":%lu},"
             "\"wifi_rssi\":%d,\"ip\":\"%s\",\"uptime_s\":%lu,"
             "\"reset_reason\":\"%s\",\"reset_detail\":\"%s\",\"heap\":%u}",
             valid ? String(temperature, 2).c_str() : "null", sensor_state(), (unsigned long)sensor_errors,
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
// The text goes in the heap, never in the stack: while the server sends, the core's yield() runs the SDK on top of this
// function, and with 700 B taken here the 4 KB of stack ran out when the owner's preferences arrived (the board reset).
static void http_state() {
    const size_t cap = state_json(nullptr, 0) + 8;  // a digit more in the second pass still fits
    char* body = (char*)malloc(cap);
    if (body == nullptr) {
        server.send(503, "text/plain; charset=utf-8", "no memory now: try again\n");
        return;
    }
    state_json(body, cap);
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", body);
    free(body);
}

#ifdef HEATLATCH_CLOUD
static uint8_t relay_code(uint8_t i) {
    const char* s = relay_status(i);
    return strcmp(s, "on") == 0        ? HEATLATCH_COOL_STATE_ON
           : strcmp(s, "waiting") == 0 ? HEATLATCH_COOL_STATE_WAITING
           : strcmp(s, "off") == 0     ? HEATLATCH_COOL_STATE_OFF
                                       : HEATLATCH_COOL_STATE_DISABLED;
}

template <class Side>  // cool and heat: two structs of the contract with the same fields
static void side_fill(Side& o, uint8_t i) {
    const Control& c = control_of(i);
    o.enabled = c.enabled;
    o.on_at = c.on_at;
    o.off_at = c.off_at;
    o.min_off_s = c.min_off_s;
    o.on_if_sensor_fails = c.on_if_sensor_fails;
    o.state = relay_code(i);
    o.relay = relays[i].state.on;
    o.wait_s = (uint16_t)relay_wait_s(i);
}

// The same state as GET /state, in the struct of the contract (contract/, its newest version).
void heatlatch_state_fill(HeatlatchState& o) {
    static_assert(HEATLATCH_COOL_STATE_ON == HEATLATCH_HEAT_STATE_ON &&
                      HEATLATCH_COOL_STATE_WAITING == HEATLATCH_HEAT_STATE_WAITING &&
                      HEATLATCH_COOL_STATE_OFF == HEATLATCH_HEAT_STATE_OFF &&
                      HEATLATCH_COOL_STATE_DISABLED == HEATLATCH_HEAT_STATE_DISABLED,
                  "cool.state and heat.state have the same values, in the same order");
    o.temperature = sensor_failed ? NAN : temperature;  // NAN: null on the page
    o.sensor = sensor_failed ? HEATLATCH_SENSOR_FAULT : isnan(temperature) ? HEATLATCH_SENSOR_READING : HEATLATCH_SENSOR_OK;
    o.sensor_errors = sensor_errors;
    side_fill(o.cool, 0);
    side_fill(o.heat, 1);
    o.wifi_rssi = (int8_t)WiFi.RSSI();
    const IPAddress ip = WiFi.localIP();
    for (uint8_t i = 0; i < 4; i++) o.ip[i] = ip[i];
    o.uptime_s = millis() / 1000;
    strncpy(o.reset_reason, reset_reason.c_str(), sizeof(o.reset_reason) - 1);  // o comes zeroed: the '\0' is there
    strncpy(o.reset_detail, reset_detail, sizeof(o.reset_detail) - 1);
    o.heap = ESP.getFreeHeap();
}
#endif

// --- Pages ---

// The response goes out in pieces (chunked): the pages are 9 to 13 KB and the ESP8266 is short on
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
    void add(char c) { put(&c, 1, false); }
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

// Starts a page in the language picked for this request (page_lang_pick). page_style.h has the CSS.
static void page_begin(Page& o, PGM_P title, bool refresh) {
    o.add_P(PSTR("<!doctype html><html lang=\""));
    o.add_P(page_lang == Lang::pt ? PSTR("pt-BR") : PSTR("en"));
    o.add_P(PSTR("\"><head><meta charset=\"utf-8\">"
                 "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                 "<meta name=\"color-scheme\" content=\"light dark\">"));
    if (refresh) o.add_P(PSTR("<meta http-equiv=\"refresh\" content=\"5\">"));
    o.add_P(PSTR("<title>"));
    o.add_P(title);
    o.add_P(PSTR("</title><style>"));
    o.add_P(CSS);
    o.add_P(PSTR("</style></head><body><main class=\"tf-page\">"));
}

static void page_end(Page& o) {
    o.add_P(PSTR("</main></body></html>"));
    o.end();
}

// A text that comes from outside (the network's name), safe inside the HTML. It goes straight into
// the page: no String grows on the way.
static void html_escape(Page& o, const char* s) {
    for (; *s != '\0'; s++) {
        if (*s == '<') o.add_P(PSTR("&lt;"));
        else if (*s == '>') o.add_P(PSTR("&gt;"));
        else if (*s == '&') o.add_P(PSTR("&amp;"));
        else if (*s == '"') o.add_P(PSTR("&quot;"));
        else o.add(*s);
    }
}

// An icon of page_style.h; `color` is the class that colors it ("" = the color of the text).
static void icon(Page& o, uint8_t size, PGM_P color, PGM_P shape) {
    o.addf_P(PSTR("<svg aria-hidden=\"true\" width=\"%u\" height=\"%u\" viewBox=\"0 0 24 24\" class=\""), size, size);
    o.add_P(color);
    o.add_P(PSTR("\">"));
    o.add_P(shape);
    o.add_P(PSTR("</svg>"));
}

// 24.4 (24,4 in Portuguese), with a true minus sign, like the cloud page. At most 8 bytes ("−50.0" is 7): it fits
// inside the String object, with no allocation.
static String deg_text(float v) {
    char t[16];
    if (fabsf(v) < 0.05f) v = 0.0f;  // never "-0.0"
    snprintf_P(t, sizeof(t), PSTR("%s%.1f"), v < 0.0f ? "−" : "", fabsf(v));
    if (page_lang == Lang::pt) {
        for (char* p = t; *p; p++) {
            if (*p == '.') *p = ',';
        }
    }
    return t;
}

static void uptime(Page& o) {
    const unsigned long m = millis() / 60000;
    if (m < 1) {
        o.add_P(TR("less than 1 min", "menos de 1 min"));
    } else if (m < 60) {
        o.addf_P(PSTR("%lu min"), m);
    } else if (m < 1440) {
        o.addf_P(PSTR("%lu h %lu min"), m / 60, m % 60);
    } else {
        o.addf_P(PSTR("%lu d %lu h"), m / 1440, m / 60 % 24);
    }
}

// "−61 dBm", with the minus sign and a space that does not break the line
static void signal_text(Page& o) {
    const int rssi = WiFi.RSSI();
    o.addf_P(PSTR("%s%d&nbsp;dBm"), rssi < 0 ? "−" : "", abs(rssi));
}

static void ip_text(Page& o) {
    const IPAddress ip = WiFi.localIP();
    o.addf_P(PSTR("%u.%u.%u.%u"), ip[0], ip[1], ip[2], ip[3]);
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

static PGM_P control_title(bool cold) {
    return cold ? TR("Cool", "Esfriar") : TR("Heat", "Aquecer");
}

static PGM_P control_color(bool cold) {
    return cold ? PSTR("c") : PSTR("h");
}

static PGM_P control_icon(bool cold) {
    return cold ? ICON_COOL : ICON_HEAT;
}

// The sentence under the temperature: what the thermostat is doing.
static void summary(Page& o) {
    const bool cooling = relays[0].state.on;
    const bool cool_waits = strcmp(relay_status(0), "waiting") == 0;
    const bool heat_waits = strcmp(relay_status(1), "waiting") == 0;
    if (sensor_failed) {
        // the note at the top says the sensor failed; before any reading there is nothing to add
        if (isnan(temperature)) return;
        o.add_P(PSTR("<p class=\"hl-say hl-off\"><span>"));
        o.addf_P(TR("Last reading: %s °C", "Última leitura: %s °C"), deg_text(temperature).c_str());
    } else if (isnan(temperature)) {
        o.add_P(PSTR("<p class=\"hl-say hl-off\"><span>"));
        o.add_P(TR("Reading the sensor…", "Lendo o sensor…"));
    } else if (cooling || relays[1].state.on) {
        o.add_P(PSTR("<p class=\"hl-say\">"));
        icon(o, 18, control_color(cooling), control_icon(cooling));
        o.add_P(PSTR("<span>"));
        o.addf_P(cooling ? TR("Cooling down to %s °C", "Esfriando até %s °C")
                         : TR("Heating up to %s °C", "Aquecendo até %s °C"),
                 deg_text(cooling ? config.cool.off_at : config.heat.off_at).c_str());
    } else if (cool_waits || heat_waits) {
        o.add_P(PSTR("<p class=\"hl-say\">"));
        icon(o, 18, PSTR("hl-off"), ICON_CLOCK);
        o.add_P(PSTR("<span>"));
        o.add_P(cool_waits ? TR("Waiting to cool", "Aguardando para esfriar")
                           : TR("Waiting to heat", "Aguardando para aquecer"));
    } else {
        o.add_P(PSTR("<p class=\"hl-say hl-off\"><span>"));
        o.add_P(!config.cool.enabled && !config.heat.enabled
                    ? TR("Both controls are disabled", "Os dois controles estão desativados")
                    : TR("Between the bands: nothing on", "Entre as faixas: nada ligado"));
    }
    o.add_P(PSTR("</span></p>"));
}

// One lane of the ruler: the band of an ENABLED control and its two temperatures, outside the band.
// `mark` is where the temperature is (% of the lane; NAN = no reading): a number it would cover
// (less than 18 % away) goes to 8 px past it, and never closer than 6 px to its band.
static void ruler_lane(Page& o, uint8_t i, float lo, float span, float mark) {
    const Control& c = control_of(i);
    if (!c.enabled) return;
    const float a = fminf(c.on_at, c.off_at), b = fmaxf(c.on_at, c.off_at);
    const float left = (a - lo) / span * 100.0f, right = (b - lo) / span * 100.0f;
    const bool left_covered = mark > left - 18.0f && mark < left + 2.0f;
    const bool right_covered = mark > right - 2.0f && mark < right + 18.0f;
    o.add_P(PSTR("<div class=\"hl-lane\"><span>"));
    o.add_P(control_title(i == 0));
    o.add_P(PSTR("</span><div><i class=\""));
    o.add_P(control_color(i == 0));
    o.addf_P(PSTR("\" style=\"left:%.2f%%;width:%.2f%%\"></i>"), left, right - left);
    // the side of the lane, then the band's edge and the mark (0 when it is not near) as distances from it
    const auto number = [&o](PGM_P side, float edge, float past, float v) {
        o.add_P(PSTR("<span style=\""));
        o.add_P(side);
        o.addf_P(PSTR(":max(%.2f%% + 6px,%.2f%% + 8px)\">"), edge, past);
        o.add(deg_text(v));
        o.add_P(PSTR("</span>"));
    };
    number(PSTR("right"), 100.0f - left, left_covered ? 100.0f - mark : 0.0f, a);
    number(PSTR("left"), right, right_covered ? mark : 0.0f, b);
    o.add_P(PSTR("</div></div>"));
}

// The ruler: one lane per enabled control, on the same scale, and the temperature across them. The
// scale goes past the lowest and the highest value by 2 °C or 25 % of the interval, whichever is larger
// (30 % when a number is as long as "−18.4" or "120.0", so that it stays inside the lane on a phone).
static void ruler(Page& o) {
    const Control& c = config.cool;
    const Control& h = config.heat;
    if (!c.enabled && !h.enabled) return;
    const bool reading = temperature_ok();
    float lo = reading ? temperature : INFINITY, hi = reading ? temperature : -INFINITY;
    if (c.enabled) lo = fminf(lo, c.off_at), hi = fmaxf(hi, c.on_at);
    if (h.enabled) lo = fminf(lo, h.on_at), hi = fmaxf(hi, h.off_at);
    const float margin = fmaxf(2.0f, (hi - lo) * (lo <= -9.95f || hi >= 99.95f ? 0.3f : 0.25f));
    lo -= margin;
    const float span = hi + margin - lo;
    const float mark = reading ? (temperature - lo) / span : NAN;

    o.add_P(PSTR("<div role=\"img\" class=\"hl-ruler"));
    if (reading) o.addf_P(PSTR(" hl-read\" style=\"--t:%.4f"), mark);
    o.add_P(PSTR("\" aria-label=\""));
    o.add_P(TR("Relay bands: ", "Faixas dos relés: "));
    if (c.enabled) {
        o.addf_P(TR("cool from %s down to %s °C", "esfriar de %s até %s °C"), deg_text(c.on_at).c_str(),
                 deg_text(c.off_at).c_str());
    }
    if (c.enabled && h.enabled) o.add_P(PSTR("; "));
    if (h.enabled) {
        o.addf_P(TR("heat from %s up to %s °C", "aquecer de %s até %s °C"), deg_text(h.on_at).c_str(),
                 deg_text(h.off_at).c_str());
    }
    if (reading) o.addf_P(TR("; temperature %s °C", "; temperatura %s °C"), deg_text(temperature).c_str());
    o.add_P(PSTR("\">"));
    ruler_lane(o, 0, lo, span, mark * 100.0f);
    ruler_lane(o, 1, lo, span, mark * 100.0f);
    if (reading) {
        o.add_P(PSTR("<div class=\"hl-mark\"></div><span class=\"hl-now\">"));
        o.addf_P(TR("now %s", "agora %s"), deg_text(temperature).c_str());
        o.add_P(PSTR("</span>"));
    }
    o.add_P(PSTR("</div>"));
}

// One row per ENABLED control; a disabled one only shows up in /config.
static void relay_row(Page& o, uint8_t i) {
    const Control& c = control_of(i);
    if (!c.enabled) return;
    const bool on = relays[i].state.on;
    const bool waiting = strcmp(relay_status(i), "waiting") == 0;
    o.add_P(PSTR("<div class=\"hl-relay\"><span class=\"hl-ico\">"));
    icon(o, 20, control_color(i == 0), control_icon(i == 0));
    o.add_P(PSTR("</span><div><div class=\"hl-row\"><h2 class=\"tf-heading\">"));
    o.add_P(control_title(i == 0));
    o.add_P(PSTR(" <span>· "));
    o.addf_P(TR("relay %u", "relé %u"), i + 1);
    o.add_P(PSTR("</span></h2><span class=\"tf-badge"));
    o.add_P(on ? PSTR(" hl-on\">") : waiting ? PSTR(" hl-wait\">") : PSTR("\">"));
    if (waiting) icon(o, 14, PSTR(""), ICON_CLOCK);
    o.add_P(on ? TR("On", "Ligado") : waiting ? TR("Waiting", "Aguardando") : TR("Off", "Desligado"));
    o.add_P(PSTR("</span></div>"));
    if (waiting || sensor_failed) {
        o.add_P(PSTR("<p class=\"hl-note\">"));
        if (waiting) {
            const uint32_t wait = relay_wait_s(i);
            if (relays[1 - i].state.on) {
                o.add_P(TR("Waiting for the other relay to turn off", "Aguardando o outro relé desligar"));
            } else if (wait > 0) {
                o.addf_P(TR("Turns on in %lu s (minimum off time)", "Liga em %lu s (espera para religar)"),
                         (unsigned long)wait);
            } else {
                o.add_P(TR("Turning on…", "Ligando…"));
            }
        } else {
            o.add_P(on ? TR("On because the sensor failed", "Ligado pela falha do sensor")
                       : TR("Off until the sensor is back", "Desligado até o sensor voltar"));
        }
        o.add_P(PSTR("</p>"));
    }
    o.add_P(PSTR("<p class=\"tf-muted hl-lims\"><span>"));
    o.add_P(TR("Turns on at", "Liga em"));
    o.addf_P(PSTR(" %s °C</span><span>"), deg_text(c.on_at).c_str());
    o.add_P(TR("Turns off at", "Desliga em"));
    o.addf_P(PSTR(" %s °C</span></p></div></div>"), deg_text(c.off_at).c_str());
}

// "label … value" in the board's card; the value and the end of the row come from the caller
static void board_row(Page& o, PGM_P label) {
    o.add_P(PSTR("<div><dt>"));
    o.add_P(label);
    o.add_P(PSTR("</dt><dd>"));
}

static void board_card(Page& o) {
    o.add_P(PSTR("<section class=\"tf-card\" style=\"gap:8px\"><h2 class=\"tf-heading\">"));
    o.add_P(TR("Board", "Placa"));
    o.add_P(PSTR("</h2><dl>"));
    board_row(o, PSTR("Wi-Fi"));
    if (wifi_connected) {
        html_escape(o, wifi_saved_network().c_str());
        o.add_P(PSTR(" · "));
        signal_text(o);
    } else {
        o.add_P(TR("no network", "sem rede"));
    }
    o.add_P(PSTR("</dd></div>"));
    board_row(o, TR("Up for", "Ligado há"));
    uptime(o);
    o.add_P(PSTR("</dd></div>"));
    if (wifi_connected) {
        board_row(o, TR("Local network address", "Endereço na rede local"));
        o.add_P(PSTR("<a href=\"http://"));
        ip_text(o);
        o.add_P(PSTR("/\">"));
        ip_text(o);
        o.add_P(PSTR("</a></dd></div>"));
    }
    board_row(o, TR("Last reset", "Último reinício"));
    html_escape(o, reset_reason.c_str());
    if (reset_detail[0] != '\0') o.addf_P(PSTR(" (%s)"), reset_detail);
    o.add_P(PSTR("</dd></div>"));
    board_row(o, TR("Free memory", "Memória livre"));
    o.addf_P(PSTR("%s KB</dd></div></dl></section>"), deg_text(ESP.getFreeHeap() / 1024.0f).c_str());
}

// A note at the top of the page. `opening` is what follows class="tf-note
static void note_begin(Page& o, PGM_P opening, PGM_P shape) {
    o.add_P(PSTR("<div class=\"tf-note"));
    o.add_P(opening);
    icon(o, 20, PSTR(""), shape);
    o.add_P(PSTR("<div>"));
}

// GET /: the dashboard, reloading every 5 s.
static void http_dashboard() {
    page_lang_pick();
    Page o("text/html; charset=utf-8");
    page_begin(o, PSTR("HeatLatch"), true);
    if (sensor_failed) {
        // no role="alert": the page reloads every 5 s and a screen reader would repeat it each time
        note_begin(o, PSTR(" tf-note-danger\">"), ICON_ERROR);
        o.add_P(PSTR("<b>"));
        o.add_P(TR("No sensor reading", "Sem leitura do sensor"));
        o.add_P(PSTR("</b><br>"));
        o.add_P(TR("Check the sensor cable. The relays follow what was set for this failure.",
                   "Confira o cabo do sensor. Os relés seguem o que foi configurado para essa falha."));
        o.add_P(PSTR("</div></div>"));
    }
    o.add_P(PSTR("<section class=\"tf-card\"><div class=\"hl-hero\"><h1 class=\"tf-muted\">"));
    o.add_P(TR("Temperature", "Temperatura"));
    o.add_P(temperature_ok() ? PSTR("</h1><div class=\"hl-num\">") : PSTR("</h1><div class=\"hl-num hl-off\">"));
    if (temperature_ok()) {
        o.add(deg_text(temperature));
    } else {
        o.add_P(PSTR("--"));
    }
    o.add_P(PSTR("<small>°C</small></div>"));
    summary(o);
    // the settings: only an icon, in the card's top right corner
    o.add_P(PSTR("<a class=\"tf-button hl-gear\" href=\"/config\" aria-label=\""));
    o.add_P(TR("Settings", "Configurar"));
    o.add_P(PSTR("\" title=\""));
    o.add_P(TR("Settings", "Configurar"));
    o.add_P(PSTR("\">"));
    icon(o, 20, PSTR(""), ICON_SETTINGS);
    o.add_P(PSTR("</a></div>"));
    ruler(o);
    o.add_P(PSTR("</section>"));

    if (config.cool.enabled || config.heat.enabled) {
        o.add_P(PSTR("<section class=\"tf-card\" aria-label=\""));
        o.add_P(TR("Relays", "Relés"));
        o.add_P(PSTR("\">"));
        relay_row(o, 0);
        relay_row(o, 1);
    } else {
        o.add_P(PSTR("<section class=\"tf-card\"><div><h2 class=\"tf-heading\">"));
        o.add_P(TR("Relays", "Relés"));
        o.add_P(PSTR("</h2><p class=\"tf-muted\">"));
        o.add_P(TR("No relay turns on until you enable Cool or Heat.",
                   "Nenhum relé liga até você ativar o Esfriar ou o Aquecer."));
        o.add_P(PSTR("</p></div><a class=\"tf-button tf-button-primary\" href=\"/config\">"));
        o.add_P(TR("Settings", "Configurar"));
        o.add_P(PSTR("</a>"));
    }
    o.add_P(PSTR("</section>"));
    board_card(o);
    page_end(o);
}

// The reason of a rejection, by its code; it goes after "Not saved:".
static PGM_P reject_html(const String& r) {
    if (r == "cool_range")
        return TR("for cooling, each temperature goes from -50 to 120 °C, 0.2 to 10 °C apart.",
                  "no esfriar, cada temperatura vai de -50 a 120 °C, com 0,2 a 10 °C entre elas.");
    if (r == "cool_order")
        return TR("for cooling, “turns on at” must be higher than “turns off at”.",
                  "no esfriar, o “liga em” tem de ser maior que o “desliga em”.");
    if (r == "heat_range")
        return TR("for heating, each temperature goes from -50 to 120 °C, 0.2 to 10 °C apart.",
                  "no aquecer, cada temperatura vai de -50 a 120 °C, com 0,2 a 10 °C entre elas.");
    if (r == "heat_order")
        return TR("for heating, “turns on at” must be lower than “turns off at”.",
                  "no aquecer, o “liga em” tem de ser menor que o “desliga em”.");
    if (r == "min_off")
        return TR("the minimum off time goes from 0 to 3600 s.", "a espera para religar vai de 0 a 3600 s.");
    if (r == "overlap")
        return TR("heating must turn off no higher than the temperature where cooling turns off. "
                  "Otherwise the two fight each other.",
                  "o aquecer tem de desligar até a temperatura em que o esfriar desliga. Senão os dois brigam.");
    if (r == "both_on_fault")
        return TR("only one of the two may turn on if the sensor fails.",
                  "só um dos dois pode ligar se o sensor falhar.");
    if (r == "number") return TR("some field is not a number.", "algum campo não é número.");
    return nullptr;
}

// The link back and the title of /config and /portal.
static void page_header(Page& o, PGM_P target, PGM_P back, PGM_P title) {
    o.add_P(PSTR("<header><a class=\"hl-back\" href=\""));
    o.add_P(target);
    o.add_P(PSTR("\">"));
    icon(o, 18, PSTR(""), ICON_BACK);
    o.add_P(back);
    o.add_P(PSTR("</a><h1 class=\"tf-title\">"));
    o.add_P(title);
    o.add_P(PSTR("</h1></header>"));
}

// A number field of the settings form, named p_name: a temperature, or the wait in seconds. A
// temperature carries no inputmode: the iPhone's decimal keyboard has no minus sign.
static void number_field(Page& o, PGM_P label, char p, PGM_P name, float value, bool seconds) {
    char id[12];
    snprintf_P(id, sizeof(id), PSTR("%c_"), p);
    strncat_P(id, name, sizeof(id) - 3);
    o.addf_P(PSTR("<div class=\"tf-field\"><label class=\"tf-label\" for=\"%s\">"), id);
    o.add_P(label);
    o.addf_P(PSTR("</label><input id=\"%s\" name=\"%s\" type=\"number\" required "), id, id);
    if (seconds) {
        o.addf_P(PSTR("class=\"tf-input hl-wide\" inputmode=\"decimal\" min=\"0\" max=\"%u\" step=\"1\" value=\"%.0f\">"
                      "<span aria-hidden=\"true\">"),
                 MIN_OFF_MAX_S, value);
        o.add_P(TR("seconds", "segundos"));
    } else {
        o.addf_P(PSTR("class=\"tf-input\" min=\"%.0f\" max=\"%.0f\" step=\"0.1\" value=\"%.1f\">"
                      "<span aria-hidden=\"true\">°C"),
                 TEMP_MIN, TEMP_MAX, value);
    }
    o.add_P(PSTR("</span></div>"));
}

// The card of one control; prefix "c" (cool) or "h" (heat).
static void config_fields(Page& o, uint8_t i) {
    const Control& c = control_of(i);
    const bool cold = i == 0;
    const char p = cold ? 'c' : 'h';
    o.add_P(PSTR("<div class=\"tf-card\" role=\"group\" aria-label=\""));
    o.add_P(control_title(cold));
    o.add_P(PSTR("\"><div class=\"hl-top\"><span class=\"hl-ico\">"));
    icon(o, 20, control_color(cold), control_icon(cold));
    o.add_P(PSTR("</span><div><h2 class=\"tf-heading\">"));
    o.add_P(control_title(cold));
    o.add_P(PSTR("</h2><p class=\"tf-muted\">"));
    o.addf_P(TR("Relay %u", "Relé %u"), i + 1);
    o.add_P(PSTR(" · "));
    o.add_P(cold ? TR("turns on when warm", "liga com calor") : TR("turns on when cold", "liga com frio"));
    o.addf_P(PSTR("</p></div><input class=\"tf-switch\" type=\"checkbox\" role=\"switch\" id=\"%c_enabled\" "
                  "name=\"%c_enabled\" value=\"1\" aria-label=\""),
             p, p);
    o.add_P(control_title(cold));
    o.add_P(PSTR(" "));
    o.add_P(TR("enabled", "ativo"));
    o.add_P(c.enabled ? PSTR("\" checked>") : PSTR("\">"));
    // both words go in the page; the CSS shows the one of the switch, which comes before the label only for that
    o.addf_P(PSTR("<label class=\"tf-muted\" for=\"%c_enabled\"><span>"), p);
    o.add_P(TR("enabled", "ativo"));
    o.add_P(PSTR("</span><span>"));
    o.add_P(TR("disabled", "desativado"));
    o.add_P(PSTR("</span></label></div><div class=\"hl-set\"><div class=\"hl-two\">"));
    number_field(o, TR("Turns on at", "Liga em"), p, PSTR("on"), c.on_at, false);
    number_field(o, TR("Turns off at", "Desliga em"), p, PSTR("off"), c.off_at, false);
    o.add_P(PSTR("</div>"));
    if (!cold) {
        o.add_P(PSTR("<p class=\"tf-muted\">"));
        o.add_P(TR("It must turn off no higher than where cooling turns off, so the two are never on together.",
                   "Precisa desligar até onde o esfriar desliga, para os dois nunca ligarem juntos."));
        o.add_P(PSTR("</p>"));
    }
    o.add_P(PSTR("</div><div class=\"hl-set\">"));
    number_field(o, TR("Minimum off time", "Espera mínima para religar"), p, PSTR("min_off"), c.min_off_s, true);
    if (cold) {
        o.add_P(PSTR("<p class=\"tf-muted\">"));
        o.add_P(TR("The minimum off time protects a compressor or a motor.", "A espera protege compressor ou motor."));
        o.add_P(PSTR("</p>"));
    }
    o.add_P(PSTR("</div><label class=\"hl-row hl-fail\">"));
    o.add_P(TR("Turn on if the sensor fails", "Ligar se o sensor falhar"));
    o.addf_P(PSTR("<input class=\"tf-switch\" type=\"checkbox\" role=\"switch\" name=\"%c_fail\" value=\"1\""), p);
    o.add_P(c.on_if_sensor_fails ? PSTR(" checked></label></div>") : PSTR("></label></div>"));
}

// GET /config: the two controls and the network. It does not reload by itself (so as not to wipe
// what is being typed). After a rejection the fields are back with the saved values, so the reason
// goes at the top and no field is marked.
static void http_config() {
    page_lang_pick();
    String r = server.arg("r");
    Page o("text/html; charset=utf-8");
    page_begin(o, TR("HeatLatch settings", "Configurar o HeatLatch"), false);
    page_header(o, PSTR("/"), TR("Dashboard", "Painel"), TR("Settings", "Configurar"));
    if (r == "ok") {
        note_begin(o, PSTR("\" role=\"status\">"), ICON_OK);
        o.add_P(TR("Settings saved. They go to the board's memory in 5 s.",
                   "Configuração salva. Vai para a memória da placa em 5 s."));
        o.add_P(PSTR("</div></div>"));
    } else if (PGM_P error = reject_html(r)) {
        note_begin(o, PSTR(" tf-note-danger\" role=\"alert\">"), ICON_ERROR);
        o.add_P(PSTR("<b>"));
        o.add_P(TR("Not saved:", "Não salvou:"));
        o.add_P(PSTR("</b> "));
        o.add_P(error);
        o.add_P(PSTR("</div></div>"));
    }
    o.add_P(PSTR("<form class=\"hl-form\" method=\"post\" action=\"/settings\">"));
    config_fields(o, 0);
    config_fields(o, 1);
    o.add_P(PSTR("<button class=\"tf-button tf-button-primary\" type=\"submit\">"));
    o.add_P(TR("Save", "Salvar"));
    o.add_P(PSTR("</button></form><section class=\"tf-card hl-close\"><div><h2 class=\"tf-heading\">Wi-Fi</h2>"
                 "<p class=\"tf-muted\" style=\"margin-top:4px\">"));
    html_escape(o, wifi_saved_network().c_str());
    if (wifi_connected) {
        o.add_P(PSTR(" · "));
        signal_text(o);
        o.add_P(PSTR(" · "));
        ip_text(o);
    }
    o.add_P(PSTR("</p></div><form method=\"post\" action=\"/portal\"><button class=\"tf-button\" type=\"submit\">"));
    o.add_P(TR("Change Wi-Fi network", "Trocar rede Wi-Fi"));
    o.add_P(PSTR("</button></form><p class=\"tf-muted\">"));
    o.addf_P(TR("Opens the Wi-Fi setup for 3 min, right here and on the network %s (password %s). The thermostat "
                "keeps working.",
                "Abre a configuração do Wi-Fi por 3 min, aqui mesmo e na rede %s (senha %s). O termostato continua "
                "funcionando."),
             NETWORK_NAME, portal_password);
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
    page_header(o, PSTR("/config"), TR("Settings", "Configurar"),
                TR("Opening the Wi-Fi setup", "Abrindo a configuração do Wi-Fi"));
    o.add_P(PSTR("<p class=\"hl-off\" style=\"margin-top:-8px\">"));
    o.add_P(TR("The thermostat keeps working meanwhile.",
               "O termostato continua funcionando enquanto isso."));
    o.add_P(PSTR("</p><section class=\"tf-card hl-close\"><div><h2 class=\"tf-heading\">"));
    o.add_P(TR("Reload this page", "Recarregue esta página"));
    o.add_P(PSTR("</h2><p class=\"tf-muted\">"));
    o.add_P(TR("In a few seconds it becomes the Wi-Fi setup, at this same address.",
               "Em alguns segundos ela vira a configuração do Wi-Fi, neste mesmo endereço."));
    o.add_P(PSTR("</p></div><a class=\"tf-button tf-button-primary\" href=\"/\">"));
    o.add_P(TR("Reload", "Recarregar"));
    o.add_P(PSTR("</a></section><section class=\"tf-card hl-close\"><div><h2 class=\"tf-heading\">"));
    o.add_P(TR("Or through the board's own network", "Ou pela rede da placa"));
    o.add_P(PSTR("</h2><p class=\"tf-muted\">"));
    o.add_P(TR("Connect your phone to this network and open 192.168.4.1:",
               "Conecte o celular nesta rede e abra 192.168.4.1:"));
    o.add_P(PSTR("</p></div><div class=\"hl-two\" style=\"gap:8px\"><div class=\"hl-code\"><p class=\"tf-muted\">"));
    o.add_P(TR("Network", "Rede"));
    o.addf_P(PSTR("</p><code>%s</code></div><div class=\"hl-code\"><p class=\"tf-muted\">"), NETWORK_NAME);
    o.add_P(TR("Password", "Senha"));
    o.addf_P(PSTR("</p><code>%s</code></div></div></section><p class=\"tf-muted\">"), portal_password);
    o.add_P(TR("It closes by itself in 3 min. If nobody uses it, the thermostat's dashboard is back at this address.",
               "Fecha sozinha em 3 min. Se ninguém usar, o painel do termostato volta neste endereço."));
    o.add_P(PSTR("</p>"));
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
    wm.startConfigPortal(NETWORK_NAME, portal_password);
    portal_open = wm.getConfigPortalActive();
    if (!portal_open) {
        Serial.println("ERROR: the wifi portal did not open");
        server_run(true);
        return;
    }
    Serial.printf("wifi portal open (%s): connect a phone to the network \"%s\", password \"%s\", and open "
                  "http://%s/%s\n",
                  reason, NETWORK_NAME, portal_password, WiFi.softAPIP().toString().c_str(),
                  has_network ? " (it closes by itself in 3 min)" : "");
}

// The password of the portal: the stored one, or one drawn and stored now (the first boot, or an unusable record).
static void password_load() {
    SavedPassword p;
    EEPROM.get(PASSWORD_ADDRESS, p);
    p.password[PASSWORD_N] = '\0';
    if (p.magic == SAVED_PASSWORD_MAGIC && password_valid(p.password)) {
        strcpy(portal_password, p.password);
        return;
    }
    uint8_t draw[PASSWORD_N];
    ESP.random(draw, sizeof(draw));  // the hardware generator
    password_from(draw, portal_password);
    memset(&p, 0, sizeof(p));
    p.magic = SAVED_PASSWORD_MAGIC;
    strcpy(p.password, portal_password);
    EEPROM.put(PASSWORD_ADDRESS, p);
    Serial.printf("wifi portal password drawn%s\n",
                  EEPROM.commit() ? "" : " (ERROR: not saved to flash; it is valid only until the next reset)");
}

// The SDK keeps with the network the weakest signal and the weakest security it accepts (`threshold`), but
// wifi_station_get_config does not fill them in: a config read and written back as it came would carry whatever was on the
// stack. With a limit above the real signal, the board no longer finds its own network. The values are the core's.
static bool wifi_station_read(station_config& c) {
    memset(&c, 0, sizeof(c));
    if (!wifi_station_get_config(&c)) return false;
    c.threshold.rssi = -127;
    c.threshold.authmode = c.password[0] != 0 ? AUTH_WPA_PSK : AUTH_OPEN;
    return true;
}

// Versions 0.5.0 to 0.7.1 could save the network of the cable with a wrong limit. It is put right in memory only, and only
// when the board does not connect by itself: a healthy one starts as before.
static void wifi_limit_repair() {
    station_config saved;
    if (!wifi_station_read(saved) || saved.ssid[0] == 0) return;
    Serial.println("wifi: no network yet; trying again with no signal limit");
    if (wifi_station_set_config_current(&saved)) WiFi.begin();
}

static void wifi_begin() {
    wm.setDebugOutput(false);
    wm.setHostname(NETWORK_NAME);
    wm.setConfigPortalBlocking(false);
    wm.setConnectTimeout(WIFI_CONNECT_S);
    wm.setSaveConnectTimeout(WIFI_CONNECT_S);
    wm.setAPClientCheck(true);  // with a phone on the portal, it does not close on the timeout
    // The portal neither flashes firmware, erases the network nor restarts the board: WiFiManager always registers
    // /update and /u (an update with no password), /erase, /restart and /close, for anyone who reaches the portal. These routes are registered before its
    // own (the server uses the first handler that matches) and refuse; the menu does not show them.
    static std::vector<const char*> menu = {"wifi", "info", "exit"};
    wm.setMenu(menu);
    wm.setShowInfoErase(false);
    wm.setShowInfoUpdate(false);
    wm.setWebServerCallback([]() {
        for (const char* route : {"/update", "/u", "/erase", "/restart", "/close"}) {
            wm.server->on(route, []() { wm.server->send(403, "text/plain", "refused: this portal does not do that\n"); });
        }
    });

    WiFi.persistent(true);  // the network picked in the portal is kept in flash
    WiFi.mode(WIFI_STA);
    WiFi.hostname(NETWORK_NAME);
    WiFi.setAutoReconnect(true);
    no_network_since = millis();
    password_load();  // with the radio on, which feeds the hardware random generator

    // The network only comes from the portal or from the cable: credentials compiled in would be readable in the binary.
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

    static bool limit_repaired = false;
    if (!wifi_connected && !portal_open && !limit_repaired && now - no_network_since >= WIFI_REPAIR_AFTER_MS) {
        limit_repaired = true;
        wifi_limit_repair();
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
    EEPROM.begin(PASSWORD_ADDRESS + sizeof(SavedPassword));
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

void heatlatch_save_pending() {
    if (config_dirty) config_save();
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
    if (temperature_valid(t, temperature)) {
        temperature = t;
        sensor_failures = 0;
        if (sensor_failed) {
            sensor_failed = false;
            Serial.println("sensor ok");
        }
    } else if (sensor_errors++, sensor_failures < SENSOR_FAILURES_MAX && ++sensor_failures == SENSOR_FAILURES_MAX) {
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
    Serial.printf("  portal: network \"%s\", password \"%s\" (one per board)\n", NETWORK_NAME, portal_password);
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

// --- The Wi-Fi given by a browser over the cable (Improv Serial) ---

static SerialSplitter splitter;

#ifdef HEATLATCH_CLOUD
// What the SDK's Improv reads: only whole packets (serial_packet.h). What it writes goes to the serial port.
class ImprovPort final : public Stream {
public:
    void give(const uint8_t* data, size_t n) {
        data_ = data;
        left_ = n;
    }
    int available() override { return (int)left_; }
    int read() override {
        if (left_ == 0) return -1;
        left_--;
        return *data_++;
    }
    int peek() override { return left_ == 0 ? -1 : *data_; }
    size_t write(uint8_t b) override { return Serial.write(b); }
    size_t write(const uint8_t* data, size_t n) override { return Serial.write(data, n); }
    void flush() override { Serial.flush(); }

private:
    const uint8_t* data_ = nullptr;
    size_t left_ = 0;
};
static ImprovPort improv_port;
static const uint8_t IMPROV_WIFI = 0x01;
static const uint8_t IMPROV_SCAN = 0x04;

// Joining a network holds the loop for up to 20 s and a scan for ~2 s, as the portal does: the relays stay as they are.
static void improv_packet() {
    const bool wifi = splitter.command() == IMPROV_WIFI;
    const bool scan = splitter.command() == IMPROV_SCAN;
    String old_network, old_key;
    if (wifi) {
        old_network = wifi_saved_network();
        old_key = WiFi.psk();
        if (portal_open) {
            // the portal's network and this one do not live together: the portal leaves
            wm.stopConfigPortal();
            portal_open = false;
            Serial.println("wifi portal closed: the network comes through the cable");
        }
        // The SDK joins the new network and waits for WL_CONNECTED, but leaving the old one takes a moment: without this
        // wait the old connection is taken for the new one, and a wrong password is answered as a success.
        WiFi.persistent(false);  // flash keeps the network that works until the new one connects
        WiFi.disconnect();
        for (const uint32_t t0 = millis(); WiFi.status() == WL_CONNECTED && millis() - t0 < 3000;) delay(20);
    }
    improv_port.give(splitter.packet(), splitter.size());
    DevUIImprov.loop();
    improv_port.give(nullptr, 0);
    splitter.wipe();
    if (!wifi) {
        // a scan stops a connection that was still being made
        if (scan && !portal_open && WiFi.status() != WL_CONNECTED && wifi_saved_network().length() > 0) {
            WiFi.begin();
        }
        return;
    }
    WiFi.persistent(true);
    no_network_since = millis();
    const bool ok = WiFi.status() == WL_CONNECTED;
    Serial.printf("wifi: network received through the cable: %s\n", ok ? "connected" : "did not connect");
    if (ok) {
        station_config joined;
        if (!wifi_station_read(joined) || !wifi_station_set_config(&joined)) {
            Serial.println("ERROR: the network was not saved to flash");
        }
        return;
    }
    // the one that was there comes back; if it does not connect, the portal opens by itself (wifi_update)
    if (old_network.length() > 0) {
        WiFi.begin(old_network.c_str(), old_key.length() > 0 ? old_key.c_str() : nullptr);
        Serial.printf("wifi: back to %s\n", old_network.c_str());
    } else {
        WiFi.disconnect();
        portal_start("the network of the cable did not connect");
    }
}
#else
static void improv_packet() {
    splitter.wipe();
    Serial.println("improv: not in this build (the heatlatch-cloud env of platformio.ini brings it); use the portal");
}
#endif

static void serial_update() {
    if (!Serial.available()) splitter.idle(millis());
    while (Serial.available()) {
        const uint8_t b = (uint8_t)Serial.read();
        switch (splitter.feed(b, serial_line.length() == 0)) {
            case SerialSplitter::Take::held: continue;
            case SerialSplitter::Take::packet: improv_packet(); continue;
            case SerialSplitter::Take::console: break;
        }
        const char c = (char)b;
        if (c == '\n' || c == '\r') {
            command_run(serial_line);
            serial_line = "";
        } else if (serial_line.length() < 60) {
            serial_line += c;
        }
    }
#ifdef HEATLATCH_CLOUD
    DevUIImprov.loop();  // a pairing link that was waiting for the cloud
#endif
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
#ifdef HEATLATCH_CLOUD
    DevUIImprov.begin(improv_port, "HeatLatch");
#endif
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
    // a network given through the cable holds serial_update() for up to 20 s: with the old `now`, what it leaves with
    // the time of its end would look 49 days old
    now = millis();
    relays_update(now);
    wifi_update(now);
    if (portal_requested_at != 0 && now - portal_requested_at >= 1000) {
        portal_requested_at = 0;
        portal_start("browser");
    }
    led_update(now);
    // No local pages while an update downloads (about a minute): the web server's wait for a client, mixed with the
    // download being written to flash, froze the loop until the hardware watchdog reset the board (2 of 5 updates with
    // the pages being polled, none of 8 without; none of 5 polled ones since). The relays keep being controlled.
    if (!portal_open) server_run(!cloud_downloading());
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
