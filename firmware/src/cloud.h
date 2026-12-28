// The thermostat's interface on the ThingFace cloud (CLOUD.md): the dashboard and the settings,
// over an outbound WSS connection. Only in the build with HEATLATCH_CLOUD (the heatlatch-cloud env
// of platformio.ini); without it these calls do nothing and the firmware is the plain local one.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef HEATLATCH_CLOUD
#include <DevUI.h>

#include "heatlatch_contract.h"  // made from contract/ by devui contract gen (cloud_pio.py checks it)
#endif

// --- What main.cpp gives the cloud ---
#ifdef HEATLATCH_CLOUD
// the state, in the struct of the contract; it comes zeroed
void heatlatch_state_fill(HeatlatchState& state);
#endif
// the only path by which the cloud writes: the POST /settings fields as JSON ->
// config_from_fields -> config_apply (config_validate). Returns the /config?r= code.
const char* heatlatch_apply_settings(const char* json, size_t n);
// some relay is on: the restart into a new release (OTA) waits
bool heatlatch_relays_on();
// writes to flash now a change of the settings that is still waiting to be saved: before that restart
void heatlatch_save_pending();
// the record for the product's "temperature" table, as JSON (value, time, heating, cooling); false
// with no valid sensor reading or with the clock not set yet (the SDK sets it from the server's
// time on connecting)
bool heatlatch_record_json(char* body, size_t cap);
// the language of the owner's ThingFace account ("pt-BR", "en", ...), or nullptr when the board has
// no owner: the local pages follow it (i18n.h)
void heatlatch_owner_locale(const char* locale);

#ifdef HEATLATCH_CLOUD
// At the end of each loop(): starts the SDK when the network comes up (outside the portal), handles
// the messages and hands the state to the SDK. It never waits.
void cloud_update(uint32_t now, bool wifi_connected, bool portal_open);
// Stops the SDK before the Wi-Fi portal opens (the portal may block ~20 s while it tests a network
// and needs the memory); cloud_update starts it again afterwards.
void cloud_pause(const char* reason);
// A firmware update is being downloaded: the board does not serve its local pages meanwhile (main.cpp).
bool cloud_downloading();
// the "cloud" serial command
void cloud_print();
#else
inline void cloud_update(uint32_t, bool, bool) {}
inline void cloud_pause(const char*) {}
inline bool cloud_downloading() { return false; }
void cloud_print();  // says the cloud is not in this build (cloud.cpp)
#endif
