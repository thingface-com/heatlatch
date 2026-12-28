// The thermostat's decision logic, free of Arduino: it also builds on a PC (tests/control_test.cpp).
#pragma once

#include <math.h>
#include <stdint.h>

// The two temperatures at which a relay switches, stated the way the user thinks about them:
//   on_at > off_at: COOLING (turns on when it gets warm)
//   on_at < off_at: HEATING (turns on when it gets cold)
struct Band {
    float on_at;   // deg C: reaching it (>= when cooling, <= when heating) turns the relay on
    float off_at;  // deg C: reaching it turns the relay off
};

static const float TEMP_MIN = -50.0f;  // the range of the settings; the DS18B20 itself measures -55 to 125
static const float TEMP_MAX = 120.0f;
static const float BAND_MIN = 0.2f;  // smallest distance between on_at and off_at
static const float BAND_MAX = 10.0f;
static const uint16_t MIN_OFF_MAX_S = 3600;

// The DS18B20 returns -127 with no sensor and exactly 85.0 when read before the first
// conversion (its power-on value). So 85.0 only counts as a real reading when the last valid one
// (`last`, NaN if there is none) was already next to it: a load held at 85 is not a sensor failure.
inline bool temperature_valid(float t, float last) {
    if (t == 85.0f) return fabsf(last - 85.0f) <= 2.0f;  // false with NaN
    return t > -55.0f && t < 125.0f;
}

inline bool band_cools(const Band& b) {
    return b.on_at > b.off_at;
}

inline bool band_valid(const Band& b) {
    if (!(b.on_at >= TEMP_MIN && b.on_at <= TEMP_MAX)) return false;  // also catches NaN
    if (!(b.off_at >= TEMP_MIN && b.off_at <= TEMP_MAX)) return false;
    const float width = fabsf(b.on_at - b.off_at);
    return width >= BAND_MIN && width <= BAND_MAX;
}

// The relay's new state. Between the two temperatures it stays as it is; so does it on NaN.
inline bool relay_decide(bool on, float temperature, const Band& b) {
    if (band_cools(b)) {
        if (temperature >= b.on_at) return true;
        if (temperature <= b.off_at) return false;
    } else {
        if (temperature <= b.on_at) return true;
        if (temperature >= b.off_at) return false;
    }
    return on;
}

// --- The two relays, each with its own control: relay 1 cools, relay 2 heats ---

struct Control {
    bool enabled;             // when disabled, the relay stays off
    float on_at;              // deg C
    float off_at;             // deg C
    bool on_if_sensor_fails;  // with no sensor reading: turn on (true) or off (false)
    uint16_t min_off_s;       // minimum time off before turning on again (compressor, motor)
};

struct Config {
    Control cool;  // relay 1
    Control heat;  // relay 2
};

inline Band control_band(const Control& c) {
    return Band{c.on_at, c.off_at};
}

// Why a configuration was rejected (none = it is valid).
enum class Reject {
    none,
    cool_range,     // outside TEMP_MIN..TEMP_MAX, or the two temperatures not 0.2..10 apart
    cool_order,     // cooling needs on_at > off_at
    heat_range,
    heat_order,     // heating needs on_at < off_at
    min_off,        // minimum off time above MIN_OFF_MAX_S
    overlap,        // heating would turn off above where cooling turns off: the two would fight
    both_on_fault,  // both turning on when the sensor fails would fight
};

// Each control's own values are checked whether it is enabled or not. The rules between the two apply only
// with both enabled: a disabled control keeps its relay off, so there is nothing to fight. Enabling it later
// goes through here again, and a bad pair is rejected then.
// With heating turning off no higher than where cooling turns off, the two are never on together:
// by the time heating turns on (below its off_at), cooling has already turned off (it reached its
// own off_at on the way down).
inline Reject config_validate(const Config& c) {
    if (!band_valid(control_band(c.cool))) return Reject::cool_range;
    if (!(c.cool.on_at > c.cool.off_at)) return Reject::cool_order;
    if (!band_valid(control_band(c.heat))) return Reject::heat_range;
    if (!(c.heat.on_at < c.heat.off_at)) return Reject::heat_order;
    if (c.cool.min_off_s > MIN_OFF_MAX_S || c.heat.min_off_s > MIN_OFF_MAX_S) return Reject::min_off;
    if (!c.cool.enabled || !c.heat.enabled) return Reject::none;
    if (c.heat.off_at > c.cool.off_at) return Reject::overlap;
    if (c.cool.on_if_sensor_fails && c.heat.on_if_sensor_fails) return Reject::both_on_fault;
    return Reject::none;
}

// Shifts the four temperatures together (the button); if that leaves the scale, nothing changes.
inline Config config_shift(const Config& c, float step) {
    Config shifted = c;
    shifted.cool.on_at += step;
    shifted.cool.off_at += step;
    shifted.heat.on_at += step;
    shifted.heat.off_at += step;
    return config_validate(shifted) == Reject::none ? shifted : c;
}

struct RelayState {
    bool wanted;            // what the hysteresis asks for
    bool on;                // what is on the pin
    uint32_t off_since_ms;  // when it last turned off (or the boot)
};

// One step of one relay. The hysteresis decides (with no reading yet it stays as it is; when the
// sensor fails, on_if_sensor_fails applies); the other relay being on keeps this one off (an
// interlock on top of the validation). Turning off is immediate; turning on again waits min_off_s
// since the last turn-off. Returns true when the pin changed.
inline bool relay_step(RelayState& s, const Control& c, float temperature, bool sensor_failed, bool other_on,
                       uint32_t now) {
    if (!c.enabled) {
        s.wanted = false;
    } else if (sensor_failed) {
        s.wanted = c.on_if_sensor_fails;
    } else if (!isnan(temperature)) {
        s.wanted = relay_decide(s.wanted, temperature, control_band(c));
    }
    const bool target = s.wanted && !other_on;
    if (target == s.on) return false;
    if (target && now - s.off_since_ms < (uint32_t)c.min_off_s * 1000u) return false;
    s.on = target;
    if (!target) s.off_since_ms = now;
    return true;
}

// The FLASH button, by how long it was held: a short press raises the temperatures, a long one
// lowers them, a very long one opens the Wi-Fi portal (without touching the temperatures).
static const uint32_t PRESS_LONG_MS = 800;
static const uint32_t PRESS_PORTAL_MS = 5000;
enum class Press { up, down, portal };

inline Press press_classify(uint32_t held_ms) {
    if (held_ms >= PRESS_PORTAL_MS) return Press::portal;
    if (held_ms >= PRESS_LONG_MS) return Press::down;
    return Press::up;
}
