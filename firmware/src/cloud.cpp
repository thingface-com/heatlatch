// HeatLatch on the ThingFace cloud (CLOUD.md). The page (web/index.html, published to the product
// with `devui publish`; with custom_heatlatch_ui = firmware, embedded as devui_bundle.h) shows the
// dashboard and the settings; from here go the state (the contract of contract/, its newest version) and
// the replies to the settings requests.
//
// Rules:
//   - the SDK runs by itself, in a recurrent function of the core (after each loop() and inside
//     delay()/yield()); nothing has to be called for it. What belongs to the cloud runs at the end
//     of loop(), after the relays; the callbacks only copy into small slots and the loop handles
//     them;
//   - a settings request goes through heatlatch_apply_settings (main.cpp): the same fields and the
//     same config_apply/config_validate as POST /settings. The cloud never writes the Config;
//   - the Wi-Fi portal does not go to the cloud: while it is open the SDK is stopped (the portal
//     takes the memory and may block the loop ~20 s while it tests a network);
//   - with no tab open, nothing goes out.
#include <Arduino.h>

#include "cloud.h"

#ifndef HEATLATCH_CLOUD

void cloud_print() {
    Serial.println(F("cloud: not in this build (the heatlatch-cloud env of platformio.ini brings it)"));
}

#else

#include <DevUI.h>
#include <DevUIImprov.h>
#include <DevUIOta.h>

#ifdef HEATLATCH_UI_IN_FIRMWARE
#include "devui_bundle.h"
#endif

#ifdef UMM_STATS_FULL
extern "C" {
#include <umm_malloc/umm_malloc_cfg.h>
}
#endif

#ifndef ESP_OK
#define ESP_OK 0
#endif

static const size_t REQUEST_MAX = 384;            // a settings request has ~230 B; a larger one is refused, never cut
static const uint8_t SLOTS = 2;
static const uint8_t EVENTS = 8;                  // a power of 2
static const uint32_t REQUEST_TTL_MS = 10000;     // devui.js's TIMEOUT: after that the page has given up
static const uint32_t RETRY_BEGIN_MS = 30000;     // begin refused: try again after this

// A request from the page, copied in the callback. "full" is written last by the callback and
// cleared by the loop: one producer and one consumer per slot.
struct Request {
    volatile bool full;
    uint8_t flags;
    uint16_t session;
    uint16_t n;  // REQUEST_MAX + 1: it did not fit
    uint32_t id;
    uint32_t conn;
    uint32_t generation;
    uint32_t at;
    char data[REQUEST_MAX];
};

// The callbacks may run outside the loop (in the network context): the fields of a slot or of an
// event are written before the flag that hands them over, and read after it. A single core: it is
// enough that the compiler does not reorder them.
static inline void barrier() {
    __asm__ __volatile__("" ::: "memory");
}

struct Event {
    uint8_t type;
    bool reopened;
    uint16_t session;
};

static Request slots[SLOTS];
static Event events[EVENTS];
static volatile uint8_t events_head = 0;  // the loop's
static volatile uint8_t events_tail = 0;  // the callback's
static volatile uint32_t generation = 0;  // +1 at every OFFLINE: a request from before the drop gets no reply
static volatile uint32_t dropped = 0;     // requests or events with no room
static volatile uint32_t ignored = 0;     // messages that are not requests

// The owner account's language (DEVUI_EV_PREFS), copied in the callback and handed to main.cpp
// from the loop: 0 = nothing new, 1 = a locale in owner_locale, 2 = the board has no owner.
static char owner_locale[8];
static volatile uint8_t owner_locale_news = 0;

// the loop's
static uint16_t tabs = 0;  // open tabs, for the serial console
static bool active = false;
static bool tried = false;
static uint32_t tried_at = 0;
static devui_err_t publish_result = ESP_OK;  // of the last DevUI.publish
static uint32_t requests = 0;

// The record in the product's "temperature" table, every 5 min with the cloud online. With no
// cloud, no sensor reading or no clock, that record is skipped (the SDK's offline queue is not
// used: it takes RAM, which is short).
#ifndef RECORD_PERIOD_MS
#define RECORD_PERIOD_MS (5UL * 60UL * 1000UL)
#endif
static uint32_t record_at = 0;
static bool record_done = false;
static uint32_t records_ok = 0, records_failed = 0;

static void record_result(const devui_db_result_t* r, void*) {
    if (r->status == DEVUI_DB_OK) {
        records_ok++;
        return;
    }
    records_failed++;
    Serial.printf_P(PSTR("db: record refused (status %u, result %u, error %u): %.*s\n"), (unsigned)r->status,
                    (unsigned)r->result, (unsigned)r->error_code, r->answer ? (int)(r->len > 120 ? 120 : r->len) : 0,
                    r->answer ? r->answer : "");
}

static void record_maybe(uint32_t now) {
    if (record_done && now - record_at < RECORD_PERIOD_MS) return;
    char record[160];
    if (!heatlatch_record_json(record, sizeof(record))) return;
    record_done = true;
    record_at = now;
    devui_err_t r = DevUI.dbInsert(DEVUI_DB_DEVICE, "temperature", record, record_result);
    if (r != ESP_OK) {
        records_failed++;
        Serial.printf_P(PSTR("db: the record did not go out (error %d)\n"), (int)r);
    }
}
static uint32_t loop_before = 0, loop_longest_ms = 0, step_longest_us = 0;

static void on_message(const devui_msg_t* m, void*) {
    // the page changes settings only by request (it needs the reply): everything else is counted
    // and dropped here, without taking a request's slot (a burst of loose messages from 4 tabs
    // would fill both)
    if (!(m->flags & DEVUI_REQUEST)) {
        ignored = ignored + 1;
        return;
    }
    for (Request& p : slots) {
        if (p.full) continue;
        p.flags = m->flags;
        p.session = m->session;
        p.id = m->id;
        p.conn = m->conn;
        p.generation = generation;
        p.at = millis();
        if (m->len <= REQUEST_MAX) {
            memcpy(p.data, m->data, m->len);
            p.n = (uint16_t)m->len;
        } else {
            p.n = REQUEST_MAX + 1;
        }
        barrier();
        p.full = true;
        return;
    }
    dropped = dropped + 1;  // the page gets a TIMEOUT
}

static void on_event(const devui_event_t* ev, void*) {
    DevUIImprov.onEvent(ev);  // the pairing link, for the browser on the cable
    if (ev->type == DEVUI_EV_PREFS) {
        if (ev->prefs != nullptr) {
            strncpy(owner_locale, ev->prefs->locale, sizeof(owner_locale) - 1);
            owner_locale[sizeof(owner_locale) - 1] = '\0';
            barrier();
            owner_locale_news = 1;
        } else {
            owner_locale_news = 2;
        }
        return;
    }
    if (ev->type == DEVUI_EV_OFFLINE) generation = generation + 1;
    if (ev->type != DEVUI_EV_OFFLINE && ev->type != DEVUI_EV_SESSION_OPEN && ev->type != DEVUI_EV_SESSION_CLOSE) return;
    uint8_t tail = events_tail;
    if ((uint8_t)(tail - events_head) >= EVENTS) {
        dropped = dropped + 1;
        return;
    }
    events[tail % EVENTS] = Event{(uint8_t)ev->type, ev->reopened, ev->session};
    barrier();
    events_tail = tail + 1;
}

static void reply(const Request& p, const char* code) {
    char t[48];
    int n = snprintf(t, sizeof(t), "{\"r\":\"%s\"}", code);
    devui_msg_t req = {};
    req.session = p.session;
    req.id = p.id;
    req.flags = p.flags;
    req.conn = p.conn;
    devui_err_t r = DevUI.reply(&req, t, (size_t)n);
    if (r == DEVUI_ERR_STALE_REQUEST) {
        Serial.println(F("cloud: reply dropped: the request's connection is already gone"));
    } else if (r != ESP_OK) {
        Serial.printf_P(PSTR("cloud: DevUI.reply: error %d\n"), (int)r);
    }
}

static void request_handle(const Request& p) {
    requests++;
    if (p.generation != generation || millis() - p.at > REQUEST_TTL_MS) {
        Serial.printf_P(PSTR("cloud: request from session %u dropped: the page has already given up on it\n"),
                        (unsigned)p.session);
        return;
    }
    const char* code = p.n > REQUEST_MAX ? "invalid" : heatlatch_apply_settings(p.data, p.n);
    Serial.printf_P(PSTR("cloud: settings from session %u: %s\n"), (unsigned)p.session, code);
    reply(p, code);
}

static void events_handle() {
    while (events_head != events_tail) {
        barrier();
        Event e = events[events_head % EVENTS];
        barrier();
        events_head = events_head + 1;
        switch (e.type) {
            case DEVUI_EV_OFFLINE:
                tabs = 0;  // the ones that remain come back as SESSION_OPEN on reconnection
                Serial.println(F("cloud: offline"));
                break;
            case DEVUI_EV_SESSION_OPEN:
                tabs++;
                Serial.printf_P(PSTR("cloud: tab %u opened%s (%u open)\n"), (unsigned)e.session,
                                e.reopened ? " again" : "", (unsigned)tabs);
                break;
            case DEVUI_EV_SESSION_CLOSE:
                if (tabs > 0) tabs--;
                Serial.printf_P(PSTR("cloud: tab %u closed (%u open)\n"), (unsigned)e.session,
                                (unsigned)tabs);
                break;
        }
    }
}

// --- Updates over the cloud (the SDK's docs/ota.md, "ESP8266") ---
// DevUIOta, started only once before the first DevUI.begin, with the product's firmware public key
// (FIRMWARE_KEY, from the build). An offer is accepted at any time (downloading does not touch the
// relays); the RESTART waits for both relays to be off, so as not to cut a cycle short, for up to
// OTA_RESTART_MAX_MS: after that it restarts anyway (a heater that stays on all day must not hold
// the release forever). The boot already protects the compressor: the minimum off time counts
// from boot (control.h, off_since_ms = 0). The ESP8266 does NOT roll back to the previous image by
// itself: every release must keep the cloud and DevUIOta working.
#ifndef FW_VERSION
#define FW_VERSION "0.0.0"
#endif
static const uint32_t OTA_RESTART_MAX_MS = 2UL * 60 * 60 * 1000;
static bool ota_tried = false;
static bool ota_on = false;
static bool ota_restart_due = false;
static uint32_t ota_ready_at = 0;

static int ota_offer(void*, const devui_fw_offer_t* offer, uint32_t*) {
    Serial.printf_P(PSTR("ota: offer of version %s (release %u, %u B) accepted\n"), offer->version,
                    (unsigned)offer->release, (unsigned)offer->size);
    return DEVUI_OTA_ACCEPT;
}

static int ota_ready(void*, uint32_t release) {
    // always from the loop (cloud_update), which saves a pending change of the settings first
    ota_restart_due = true;
    ota_ready_at = millis();
    Serial.printf_P(PSTR("ota: release %u verified; %s\n"), (unsigned)release,
                    heatlatch_relays_on() ? "the restart waits for the relays to turn off" : "restarting");
    return DEVUI_OTA_RESTART_LATER;
}

static void ota_begin() {
    if (ota_tried) return;
    ota_tried = true;
#ifdef FIRMWARE_KEY
    static devui_ota_hooks_t hooks = {};
    hooks.on_offer = ota_offer;
    hooks.on_ready = ota_ready;
    devui_err_t r = DevUIOta.begin(FIRMWARE_KEY, &hooks);
    ota_on = r == ESP_OK;
    Serial.printf_P(PSTR("ota: %s (error %d), version %s\n"), ota_on ? "on" : "refused", (int)r, FW_VERSION);
#else
    Serial.printf_P(PSTR("ota: built with no firmware key (custom_thingface_fw_key): no OTA, version %s\n"),
                    FW_VERSION);
#endif
}

bool cloud_downloading() {
    // online too: the SDK keeps a download that lost the connection as downloading, to resume it, and with the
    // internet out the local pages are the ones that are needed
    return ota_on && active && DevUI.status() == DEVUI_STATUS_ONLINE && DevUIOta.state() == DEVUI_OTA_DOWNLOADING;
}

// The state, by the contract: the SDK copies the values and sends by itself, only with a tab open, the whole state to
// the tab that opens and then what changed. Called at every loop: the pace is the contract's.
static void state_publish() {
    HeatlatchState s = {};
    heatlatch_state_fill(s);
    const devui_err_t r = DevUI.publish(s);
    if (r != publish_result) Serial.printf_P(PSTR("cloud: DevUI.publish: error %d\n"), (int)r);
    publish_result = r;
}

static void begin(uint32_t now) {
    tried = true;
    tried_at = now;
    events_head = events_tail;
    for (Request& p : slots) p.full = false;
    tabs = 0;
    DevUI.onMessage(on_message);
    DevUI.onEvent(on_event);
    uint32_t heap = ESP.getFreeHeap();
    ota_begin();
    devui_config_t cfg = DEVUI_CONFIG_DEFAULT();
#ifdef HEATLATCH_UI_IN_FIRMWARE
    const DevUIBundle ui = DEVUI_BUNDLE;
    cfg.bundle = ui.bundle, cfg.bundle_size = ui.bundle_size;
    cfg.manifest = ui.manifest, cfg.manifest_size = ui.manifest_size;
#endif  // without it, the interface is the one published to the product
    cfg.fw_version = FW_VERSION;  // the one the portal shows, and the OTA release's
#ifdef THINGFACE_PROJECT_KEY
    cfg.project_key = THINGFACE_PROJECT_KEY;
#endif
    devui_err_t r = DevUI.begin(cfg);  // first boot: creates the key and prints the pairing code on the serial console
    active = r == ESP_OK;
    // Before the first connection, which then announces the contract; after begin, which knows the owner: a sample of
    // the history made without one is refused by the cloud.
    if (active) state_publish();
    Serial.printf_P(PSTR("cloud: DevUI.begin: %s (error %d), device_id %s, heap %u -> %u\n"),
                    active ? "ok" : "refused", (int)r, DevUI.deviceId() ? DevUI.deviceId() : "-", heap,
                    ESP.getFreeHeap());
}

void cloud_pause(const char* reason) {
    if (!active) return;
    devui_err_t r = DevUI.stop();
    active = false;
    tried = false;  // back as soon as the portal closes and the network is up
    tabs = 0;
    Serial.printf_P(PSTR("cloud: stopped (%s): error %d\n"), reason, (int)r);
}

void cloud_update(uint32_t now, bool wifi_connected, bool portal_open) {
    uint32_t t0 = micros();
    if (loop_before != 0 && now - loop_before > loop_longest_ms) loop_longest_ms = now - loop_before;
    loop_before = now;

#ifdef CLOUD_CONTROL_BLOCK_MS
    // bench control build only: one planted block, once, to see the interval meter catch it
    static bool planted = false;
    if (!planted && now >= 90000) {
        planted = true;
        Serial.printf_P(PSTR("cloud: control: planted block of %u ms\n"), (unsigned)CLOUD_CONTROL_BLOCK_MS);
        while (millis() - now < CLOUD_CONTROL_BLOCK_MS) {
        }
    }
#endif
    // the restart into the release that on_ready put off: with the relays off, or past the limit
    if (ota_restart_due && (!heatlatch_relays_on() || millis() - ota_ready_at >= OTA_RESTART_MAX_MS)) {
        heatlatch_save_pending();  // a change made in the last seconds is still only in memory
        Serial.println(F("ota: restarting into the new release"));
        if (DevUIOta.restartNow() != ESP_OK) ota_restart_due = false;
    }
    if (portal_open) {
        cloud_pause("wifi portal");
        return;
    }
    if (!active) {
        if (wifi_connected && (!tried || now - tried_at >= RETRY_BEGIN_MS)) begin(now);
        return;
    }
    if (owner_locale_news != 0) {
        barrier();
        const uint8_t news = owner_locale_news;
        owner_locale_news = 0;
        heatlatch_owner_locale(news == 1 ? owner_locale : nullptr);
    }
    events_handle();
    for (Request& p : slots) {
        if (!p.full) continue;
        barrier();
        request_handle(p);
        barrier();
        p.full = false;
    }

#ifndef RECORD_DISABLED  // only to measure on the bench without the database
    if (DevUI.status() == DEVUI_STATUS_ONLINE) record_maybe(now);
#endif
    state_publish();
    uint32_t us = micros() - t0;
    if (us > step_longest_us) step_longest_us = us;
}

void cloud_print() {
    static const char* const NAMES[] = {"stopped", "connecting", "online"};
    devui_status_t s = active ? DevUI.status() : DEVUI_STATUS_STOPPED;
    uint32_t free_heap = 0, largest = 0;
    uint8_t frag = 0;
    ESP.getHeapStats(&free_heap, &largest, &frag);
    Serial.printf_P(PSTR("cloud: %s, device_id %s, tabs %u, publish %d, requests %lu, "
                         "dropped %lu, not requests %lu, heap %u (largest block %u)\n"),
                    (unsigned)s < 3 ? NAMES[s] : "?", active && DevUI.deviceId() ? DevUI.deviceId() : "-",
                    (unsigned)tabs, (int)publish_result, (unsigned long)requests, (unsigned long)dropped, (unsigned long)ignored, (unsigned)free_heap,
                    (unsigned)largest);
    static const char* const PHASES[] = {"idle", "downloading", "promoted", "confirming"};
    devui_ota_phase_t phase = ota_on ? DevUIOta.state() : DEVUI_OTA_IDLE;
    Serial.printf_P(PSTR("  version %s, ota %s (%s)%s\n"), FW_VERSION, ota_on ? "on" : "off",
                    (unsigned)phase < 4 ? PHASES[phase] : "?",
                    ota_restart_due ? ", restart waiting for the relays" : "");
    // since the last "cloud": the longest interval between two loop() (what the relays waited) and
    // the longest cloud step
    // and, since the boot, the least of the 4 KB of stack that was ever left
    Serial.printf_P(PSTR("  longest loop interval %lu ms, longest cloud step %lu us, lowest free stack %lu\n"),
                    (unsigned long)loop_longest_ms, (unsigned long)step_longest_us,
                    (unsigned long)ESP.getFreeContStack());
    Serial.printf_P(PSTR("  records in the temperature table: %lu written, %lu refused; the next one in %lu s\n"),
                    (unsigned long)records_ok, (unsigned long)records_failed,
                    record_done ? (unsigned long)((RECORD_PERIOD_MS - (millis() - record_at)) / 1000) : 0UL);
    static const char* const HISTORY[] = {"offline", "waiting for the cloud", "on"};  // DEVUI_HISTORY_*
    devui_history_status_t h = {};
    if (DevUI.historyStatus(&h) == ESP_OK) {
        Serial.printf_P(PSTR("  history: %s, samples waiting %lu (not sent %lu), lost %lu, refused %lu\n"),
                        (unsigned)h.state < 3 ? HISTORY[h.state] : "?", (unsigned long)(h.next - h.first),
                        (unsigned long)(h.next - h.unsent), (unsigned long)h.dropped, (unsigned long)h.refused);
    }
#ifdef UMM_STATS_FULL
    // measurement build only (-D UMM_STATS_FULL): the lowest free heap since the last "cloud"
    Serial.printf_P(PSTR("  lowest free heap %u\n"), (unsigned)umm_free_heap_size_min());
    umm_free_heap_size_min_reset();
#endif
    loop_longest_ms = 0;
    step_longest_us = 0;
}

#endif
