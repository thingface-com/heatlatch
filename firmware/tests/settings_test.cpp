// Test of the settings path (form and cloud) and of the cloud schedule, on a PC:
//   c++ -std=c++17 -I../src settings_test.cpp -o settings_test && ./settings_test
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "cloud_schedule.h"
#include "settings.h"

static int failures = 0;

static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

static bool number(const char* s, float& v) {
    return parse_number(s, std::strlen(s), v);
}

static bool seconds(const char* s, uint16_t& v) {
    return parse_seconds(s, std::strlen(s), v);
}

// The form of the POST: what comes is text; an unticked checkbox does not come.
class Form final : public FieldReader {
public:
    std::map<std::string, std::string> fields;
    bool checked(const char* name) override { return fields.count(name) > 0; }
    void text(const char* name, const char*& s, size_t& n) override {
        auto it = fields.find(name);
        value_ = it == fields.end() ? "" : it->second;
        s = value_.c_str();
        n = value_.size();
    }

private:
    std::string value_;
};

static Form base_form() {
    Form f;
    f.fields = {{"c_enabled", "1"}, {"c_on", "28,0"}, {"c_off", "27.0"}, {"c_min_off", "60"},
                {"h_enabled", "1"}, {"h_on", "24"},   {"h_off", "25"},   {"h_min_off", "10"}};
    return f;
}

static const Config CURRENT = {{false, 30.0f, 29.0f, false, 5}, {false, 20.0f, 21.0f, false, 5}};

static bool same(const Control& a, const Control& b) {
    return a.enabled == b.enabled && a.on_at == b.on_at && a.off_at == b.off_at &&
           a.on_if_sensor_fails == b.on_if_sensor_fails && a.min_off_s == b.min_off_s;
}

static bool same(const Config& a, const Config& b) {
    return same(a.cool, b.cool) && same(a.heat, b.heat);
}

static const char* from_json(const char* json, Config& updated) {
    return config_from_json(CURRENT, json, std::strlen(json), updated);
}

// the cloud's whole path, like heatlatch_apply_settings in main.cpp (without applying)
static std::string cloud(const char* json) {
    Config updated;
    const char* r = from_json(json, updated);
    if (std::strcmp(r, "ok") != 0) return r;
    return reject_code(config_validate(updated));
}

static const char* BASE_JSON =
    "{\"c_enabled\":true,\"c_on\":\"28,0\",\"c_off\":\"27.0\",\"c_min_off\":\"60\",\"c_fail\":false,"
    "\"h_enabled\":true,\"h_on\":\"24\",\"h_off\":\"25\",\"h_min_off\":\"10\",\"h_fail\":false}";

int main() {
    float v = 0;
    uint16_t s = 0;

    // the numbers
    check(number(" 28,5 ", v) && v == 28.5f, "comma and spaces: 28,5");
    check(number("27.0", v) && v == 27.0f, "dot: 27.0");
    check(number("-18,5", v) && v == -18.5f, "negative, with a comma: -18,5");
    check(!number("", v), "empty is rejected (toFloat would give 0)");
    check(!number("   ", v), "only spaces is rejected");
    check(!number("abc", v), "garbage is rejected");
    check(!number("28x", v), "a number with leftovers is rejected");
    check(!number("28,5,1", v), "two commas is rejected");
    check(number("28.000000000000000000000000000000000000000000000000001", v) && v == 28.0f,
          "a long text (beyond the stack buffer) is still valid");
    check(seconds("60", s) && s == 60, "minimum off time 60");
    check(seconds(" 3600 ", s) && s == 3600, "minimum off time 3600 with spaces");
    check(!seconds("60,5", s), "a fractional minimum off time is rejected");
    check(!seconds("-1", s), "a negative minimum off time is rejected");
    check(!seconds("65536", s), "a minimum off time above 65535 is rejected");

    // the form
    Form f = base_form();
    Config c;
    const Config expected = {{true, 28.0f, 27.0f, false, 60}, {true, 24.0f, 25.0f, false, 10}};
    check(config_from_fields(CURRENT, f, c) && same(c, expected), "a complete form becomes the candidate Config");
    f = base_form();
    f.fields.erase("c_enabled");
    f.fields["h_fail"] = "1";
    check(config_from_fields(CURRENT, f, c) && !c.cool.enabled && c.heat.on_if_sensor_fails,
          "an unticked checkbox does not come: disabled; ticked: on if the sensor fails");
    f = base_form();
    f.fields.erase("h_on");
    check(!config_from_fields(CURRENT, f, c), "a missing number field is rejected (number)");
    f = base_form();
    f.fields["c_min_off"] = "";
    check(!config_from_fields(CURRENT, f, c), "an empty minimum off time is rejected, it does not become 0");

    // the cloud: the same fields as JSON
    check(std::strcmp(from_json(BASE_JSON, c), "ok") == 0 && same(c, expected),
          "the page's JSON becomes the same Config as the form");
    check(cloud(BASE_JSON) == "ok", "a valid JSON passes config_validate");
    check(std::strcmp(from_json("{\"c_enabled\":true,\"c_on\":28.5,\"c_off\":27,\"c_min_off\":0,"
                                "\"h_on\":24,\"h_off\":25,\"h_min_off\":10}",
                                c),
                      "ok") == 0 &&
              c.cool.on_at == 28.5f && c.cool.min_off_s == 0 && !c.heat.enabled,
          "JSON numbers are valid too; a missing checkbox = unticked");
    check(cloud("{\"c_enabled\":true,\"c_on\":\"28\",\"c_off\":\"27\",\"c_min_off\":\"60\","
                "\"h_enabled\":true,\"h_on\":\"26\",\"h_off\":\"27.5\",\"h_min_off\":\"10\"}") == "overlap",
          "heat turning off above cool: overlap, as in the POST");
    check(cloud("{\"c_enabled\":true,\"c_on\":\"28\",\"c_off\":\"27\",\"c_min_off\":\"60\",\"c_fail\":true,"
                "\"h_enabled\":true,\"h_on\":\"24\",\"h_off\":\"25\",\"h_min_off\":\"10\",\"h_fail\":true}") ==
              "both_on_fault",
          "both turning on when the sensor fails: both_on_fault");
    check(cloud("{\"c_enabled\":true,\"c_on\":\"-18\",\"c_off\":-20,\"c_min_off\":\"60\","
                "\"h_on\":\"-25\",\"h_off\":\"-24\",\"h_min_off\":\"10\"}") == "ok",
          "a freezer: temperatures below zero, as text or as a number");
    check(cloud("{\"c_on\":\"-49\",\"c_off\":\"-51\",\"c_min_off\":\"60\","
                "\"h_on\":\"-60\",\"h_off\":\"-59\",\"h_min_off\":\"10\"}") == "cool_range",
          "below -50: cool_range");
    check(cloud("{\"c_enabled\":true,\"c_on\":\"26\",\"c_off\":\"27\",\"c_min_off\":\"60\","
                "\"h_on\":\"24\",\"h_off\":\"25\",\"h_min_off\":\"10\"}") == "cool_order",
          "cool with on < off: cool_order");
    check(cloud("{\"c_on\":\"28\",\"c_off\":\"27\",\"c_min_off\":\"4000\","
                "\"h_on\":\"24\",\"h_off\":\"25\",\"h_min_off\":\"10\"}") == "min_off",
          "a minimum off time above 3600: min_off");
    check(cloud("{\"c_on\":\"\",\"c_off\":\"27\",\"c_min_off\":\"60\","
                "\"h_on\":\"24\",\"h_off\":\"25\",\"h_min_off\":\"10\"}") == "number",
          "an empty field: number (never 0)");
    check(cloud("{\"c_on\":\"28\",\"c_off\":\"27\",\"c_min_off\":\"60\"}") == "number", "heat missing: number");
    check(cloud("{\"c_on\":\"none\",\"c_off\":\"27\",\"c_min_off\":\"60\","
                "\"h_on\":\"24\",\"h_off\":\"25\",\"h_min_off\":\"10\"}") == "number",
          "garbage in a field: number");

    // the cloud: what is not the expected object is "invalid", and nothing changes
    const char* invalid[] = {
        "",
        "[]",
        "{",
        "{\"c_on\":}",
        "{\"c_on\":\"28\"",
        "{\"c_on\":\"28\"} garbage",
        "{\"c\":{\"on\":28}}",
        "{\"c_on\":\"28\",\"c_on\":\"29\"}",
        "{\"c_on\":\"2\\u0038\"}",
        "{\"c_enabled\":\"yes\",\"c_on\":\"28\",\"c_off\":\"27\",\"c_min_off\":\"60\",\"h_on\":\"24\","
        "\"h_off\":\"25\",\"h_min_off\":\"10\"}",
        "{\"c_enabled\":true,\"c_on\":true,\"c_off\":\"27\",\"c_min_off\":\"60\",\"h_on\":\"24\","
        "\"h_off\":\"25\",\"h_min_off\":\"10\"}",
        "{\"c_on\":null,\"c_off\":\"27\",\"c_min_off\":\"60\",\"h_on\":\"24\",\"h_off\":\"25\","
        "\"h_min_off\":\"10\"}",
        "{\"a\":1,\"b\":2,\"c\":3,\"d\":4,\"e\":5,\"f\":6,\"g\":7,\"h\":8,\"i\":9,\"j\":10,\"k\":11,\"l\":12,"
        "\"m\":13,\"n\":14,\"o\":15,\"p\":16,\"q\":17}",
    };
    for (const char* j : invalid) {
        char what[160];
        std::snprintf(what, sizeof(what), "invalid: %.120s", j[0] ? j : "(empty)");
        check(cloud(j) == "invalid", what);
    }
    check(cloud(" { \"c_enabled\" : true , \"c_on\" : \"28\" , \"c_off\" : \"27\" , \"c_min_off\" : \"60\" , "
                "\"h_on\" : \"24\" , \"h_off\" : \"25\" , \"h_min_off\" : \"10\" , \"extra\" : 1 } ") == "ok",
          "spaces around and an extra field (ignored) are valid");

    // the codes are those of /config?r=
    check(std::strcmp(reject_code(Reject::none), "ok") == 0 &&
              std::strcmp(reject_code(Reject::cool_range), "cool_range") == 0 &&
              std::strcmp(reject_code(Reject::heat_order), "heat_order") == 0 &&
              std::strcmp(reject_code(Reject::min_off), "min_off") == 0 &&
              std::strcmp(reject_code(Reject::both_on_fault), "both_on_fault") == 0,
          "the rejection codes");

    // the cloud schedule
    CloudSchedule a;
    check(a.decide(1000, 1) == CloudSchedule::NONE, "with no tab open, nothing goes out");
    a.session_opened(7);
    check(a.decide(1000, 1) == 7, "a tab that opens gets the state right away");
    a.sent(1000, 7, 1, true);
    check(a.decide(1200, 1) == CloudSchedule::NONE, "a single tab, already with the state: nothing before the period");
    check(a.decide(5999, 1) == CloudSchedule::NONE, "nothing before the 5 s");
    check(a.decide(6000, 1) == CloudSchedule::ALL, "every 5 s, to all");
    a.sent(6000, CloudSchedule::ALL, 1, true);
    check(a.decide(6100, 2) == CloudSchedule::NONE, "changed, but less than 300 ms after the last send: it waits");
    check(a.decide(6300, 2) == CloudSchedule::ALL, "changed: it goes right away (300 ms after the last one)");
    a.sent(6300, CloudSchedule::ALL, 2, false);
    check(a.decide(6500, 2) == CloudSchedule::NONE, "refused by the SDK: it waits 1 s");
    check(a.decide(7300, 2) == CloudSchedule::ALL, "refused: again 1 s later");
    a.sent(7300, CloudSchedule::ALL, 2, false);
    a.ready();
    check(a.decide(7400, 2) == CloudSchedule::ALL, "TX_READY: again right away");
    a.sent(7400, CloudSchedule::ALL, 2, true);
    a.session_opened(9);
    check(a.decide(7500, 2) == 9, "a second tab: the state only to it");
    a.sent(7500, 9, 2, true);
    check(a.decide(7600, 2) == CloudSchedule::NONE, "after it, the period of the others goes on");
    check(a.decide(12400, 2) == CloudSchedule::ALL, "the period counts from the last send to all");
    a.session_closed(7);
    a.session_closed(9);
    check(a.sessions() == 0 && a.decide(20000, 3) == CloudSchedule::NONE, "tabs closed: nothing goes out");
    a.session_closed(9);
    check(a.sessions() == 0, "closing one too many does not go negative");
    for (uint16_t i = 1; i <= 5; i++) a.session_opened(i);
    check(a.decide(21000, 3) == CloudSchedule::ALL, "five tabs at once: to all");
    a.offline();
    check(a.sessions() == 0 && a.decide(22000, 3) == CloudSchedule::NONE, "OFFLINE: no tab counts");
    a.session_opened(3);
    a.session_closed(3);
    check(a.decide(23000, 3) == CloudSchedule::NONE, "a tab that opened and closed before the send: nothing");

    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
