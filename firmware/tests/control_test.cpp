// Test of the thermostat's decision logic and of the language choice, on a PC:
//   c++ -std=c++17 -I../src control_test.cpp -o control_test && ./control_test
#include <cmath>
#include <cstdio>

#include "control.h"
#include "i18n.h"

static int failures = 0;

static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

// cool turns on at 28, off at 27; heat turns on at 24, off at 25
static Config base_config() {
    Config c;
    c.cool = Control{true, 28.0f, 27.0f, false, 60};
    c.heat = Control{true, 24.0f, 25.0f, false, 10};
    return c;
}

int main() {
    // the hysteresis of one band
    const Band cool = {31.0f, 30.0f};
    check(band_cools(cool), "on_at > off_at is cooling");
    check(relay_decide(false, 31.0f, cool) == true, "cooling turns on at 31.0");
    check(relay_decide(false, 30.9375f, cool) == false, "cooling does not turn on at 30.9375");
    check(relay_decide(true, 30.0625f, cool) == true, "cooling stays on at 30.0625");
    check(relay_decide(true, 30.0f, cool) == false, "cooling turns off at 30.0");
    check(relay_decide(true, NAN, cool) == true && relay_decide(false, NAN, cool) == false,
          "NaN does not change the relay");
    const Band heat = {20.0f, 21.0f};
    check(!band_cools(heat), "on_at < off_at is heating");
    check(relay_decide(false, 20.0f, heat) == true, "heating turns on at 20.0");
    check(relay_decide(false, 20.0625f, heat) == false, "heating does not turn on at 20.0625");
    check(relay_decide(true, 20.9375f, heat) == true, "heating stays on at 20.9375");
    check(relay_decide(true, 21.0f, heat) == false, "heating turns off at 21.0");

    // DS18B20 readings
    check(!temperature_valid(-127.0f, 20.0f), "-127 (no sensor) is invalid");
    check(!temperature_valid(85.0f, NAN), "85.0 with no reading before it (power-on) is invalid");
    check(!temperature_valid(85.0f, 20.0f), "85.0 right after 20 (the sensor restarted) is invalid");
    check(temperature_valid(85.0f, 84.9375f) && temperature_valid(85.0f, 85.0625f), "85.0 next to the last reading is real");
    check(!temperature_valid(85.0f, 82.9f), "85.0 more than 2 degrees from the last reading is invalid");
    check(!temperature_valid(NAN, 20.0f), "NaN is invalid");
    check(temperature_valid(84.9375f, NAN), "84.9375 is valid");
    check(temperature_valid(-18.0f, NAN) && temperature_valid(110.0f, NAN), "-18 and 110 are valid");

    // one band
    check(!band_valid(Band{30.0f, 30.0f}), "on_at equal to off_at is invalid");
    check(!band_valid(Band{30.1f, 30.0f}), "a band narrower than 0.2 is invalid");
    check(!band_valid(Band{45.0f, 30.0f}), "a band wider than 10 is invalid");
    check(!band_valid(Band{NAN, 30.0f}), "on_at NaN (erased flash) is invalid");
    check(band_valid(Band{-18.0f, -20.0f}) && band_valid(Band{-1.0f, 1.0f}), "below zero, and across zero, is valid");
    check(band_valid(Band{120.0f, 119.0f}) && band_valid(Band{-49.0f, -50.0f}), "the ends of the range are valid");
    check(!band_valid(Band{120.5f, 119.0f}), "above 120 is invalid");
    check(!band_valid(Band{-49.0f, -50.5f}), "below -50 is invalid");

    // the configuration of the two relays
    const Config base = base_config();
    check(config_validate(base) == Reject::none, "the base configuration is valid");
    Config c = base;
    c.cool.on_at = 26.0f;
    check(config_validate(c) == Reject::cool_order, "cool with on_at < off_at is rejected");
    c = base;
    c.heat.on_at = 26.0f;
    check(config_validate(c) == Reject::heat_order, "heat with on_at > off_at is rejected");
    c = base;
    c.cool.on_at = 40.0f;
    check(config_validate(c) == Reject::cool_range, "cool with a band > 10 is rejected");
    c = base;
    c.heat.on_at = NAN;
    check(config_validate(c) == Reject::heat_range, "heat with NaN is rejected");
    c = base;
    c.heat.min_off_s = 3601;
    check(config_validate(c) == Reject::min_off, "a minimum off time above 3600 s is rejected");
    c = base;
    c.heat = Control{true, 26.0f, 27.5f, false, 10};
    check(config_validate(c) == Reject::overlap, "heat turning off above where cool turns off is rejected");
    c = base;
    c.heat = Control{true, 26.0f, 27.0f, false, 10};
    check(config_validate(c) == Reject::none, "heat turning off exactly where cool turns off is valid");
    c = base;
    c.heat.enabled = false;
    c.heat.on_at = 26.0f;
    check(config_validate(c) == Reject::heat_order, "a disabled control is validated too");
    c = base;
    c.cool.on_if_sensor_fails = c.heat.on_if_sensor_fails = true;
    check(config_validate(c) == Reject::both_on_fault, "both turning on when the sensor fails is rejected");

    // the rules between the two apply only with both enabled; enabling the other one later brings them back
    for (int off = 0; off < 3; off++) {
        c = base;
        c.heat = Control{true, 24.0f, 28.0f, false, 10};
        (off == 0 ? c.cool : c.heat).enabled = false;
        if (off == 2) c.cool.enabled = false;
        check(config_validate(c) == Reject::none, "heat turning off above cool is valid with either one, or both, disabled");
        c.cool.enabled = c.heat.enabled = true;
        check(config_validate(c) == Reject::overlap, "enabling both with that pair is rejected");
        c = base;
        c.cool.on_if_sensor_fails = c.heat.on_if_sensor_fails = true;
        (off == 0 ? c.cool : c.heat).enabled = false;
        if (off == 2) c.cool.enabled = false;
        check(config_validate(c) == Reject::none, "both marked for the sensor failure is valid with one disabled");
        c.cool.enabled = c.heat.enabled = true;
        check(config_validate(c) == Reject::both_on_fault, "enabling both with the two marked is rejected");
    }

    // the button shifts the four together
    const Config up = config_shift(base, 0.5f);
    check(up.cool.on_at == 28.5f && up.cool.off_at == 27.5f && up.heat.on_at == 24.5f && up.heat.off_at == 25.5f,
          "shifting by +0.5 moves the four");
    c = base;
    c.cool = Control{true, 120.0f, 119.0f, false, 60};
    const Config top = config_shift(c, 0.5f);
    check(top.cool.on_at == 120.0f, "shifting beyond 120 changes nothing");

    // one relay over time
    const Control r = base.cool;  // on at 28, off at 27, minimum off time 60 s
    RelayState s = {false, false, 0};
    check(!relay_step(s, r, 28.0f, false, false, 10000) && !s.on,
          "the minimum off time counts from boot: it does not turn on at 10 s");
    check(relay_step(s, r, 28.0f, false, false, 60000) && s.on, "it turns on at 60 s");
    check(!relay_step(s, r, 27.5f, false, false, 61000) && s.on, "between the two, it stays on");
    check(relay_step(s, r, 27.0f, false, false, 62000) && !s.on, "it turns off right away at 27.0");
    check(!relay_step(s, r, 29.0f, false, false, 100000) && !s.on,
          "it does not turn on again before the minimum off time");
    check(relay_step(s, r, 29.0f, false, false, 122000) && s.on, "it turns on again after the minimum off time");
    check(relay_step(s, r, 29.0f, false, true, 123000) && !s.on, "the other relay being on turns this one off");
    check(!relay_step(s, r, 29.0f, false, false, 124000) && !s.on,
          "the other one turned off: the minimum off time still applies");
    check(relay_step(s, r, 29.0f, false, false, 183000) && s.on, "past the minimum off time, it turns on");

    Control disabled = r;
    disabled.enabled = false;
    RelayState d = {true, true, 0};
    check(relay_step(d, disabled, 40.0f, false, false, 200000) && !d.on, "a disabled control turns the relay off");

    Control on_fault = r;
    on_fault.on_if_sensor_fails = true;
    RelayState f = {false, false, 0};
    check(relay_step(f, on_fault, NAN, true, false, 70000) && f.on,
          "a sensor failure with on_if_sensor_fails turns it on");
    RelayState g = {true, true, 0};
    check(relay_step(g, r, NAN, true, false, 70000) && !g.on,
          "a sensor failure without on_if_sensor_fails turns it off");
    RelayState h = {true, true, 0};
    check(!relay_step(h, r, NAN, false, false, 70000) && h.on, "with no reading yet, it stays as it is");

    // the button: how long it was held picks the action
    check(press_classify(799) == Press::up, "a 799 ms press goes up");
    check(press_classify(800) == Press::down, "an 800 ms press goes down");
    check(press_classify(4999) == Press::down, "a 4999 ms press goes down");
    check(press_classify(5000) == Press::portal, "a 5000 ms press opens the portal");

    // the language of the pages
    bool found = false;
    check(lang_from_tag("pt-BR", &found) == Lang::pt && found, "pt-BR is Portuguese");
    check(lang_from_tag("PT", &found) == Lang::pt && found, "PT is Portuguese");
    check(lang_from_tag("pt_PT") == Lang::pt, "pt_PT is Portuguese");
    check(lang_from_tag("en-US", &found) == Lang::en && found, "en-US is English");
    check(lang_from_tag("fr", &found) == Lang::en && !found, "fr falls back to English, and is not one of the two");
    check(lang_from_tag("ptx", &found) == Lang::en && !found, "ptx is not Portuguese");
    check(lang_from_tag(nullptr, &found) == Lang::en && !found, "no tag is English");
    check(lang_from_tag("", &found) == Lang::en && !found, "an empty tag is English");
    check(lang_from_accept_language("pt-BR,pt;q=0.9,en-US;q=0.8,en;q=0.7") == Lang::pt,
          "Accept-Language led by pt-BR is Portuguese");
    check(lang_from_accept_language("en-US,en;q=0.9,pt;q=0.8") == Lang::en,
          "Accept-Language led by en-US is English");
    check(lang_from_accept_language("fr-FR, fr;q=0.9, pt;q=0.8, en;q=0.7") == Lang::pt,
          "Accept-Language: the first of the two languages wins (pt before en)");
    check(lang_from_accept_language("de,fr;q=0.9") == Lang::en, "Accept-Language with neither is English");
    check(lang_from_accept_language("") == Lang::en && lang_from_accept_language(nullptr) == Lang::en,
          "no Accept-Language is English");

    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
