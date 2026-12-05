// The settings fields -> the candidate Config, free of Arduino: the same path for the browser's
// POST /settings and for the request that comes from the cloud (cloud.cpp). The one that applies
// it is always config_apply in main.cpp, which goes through config_validate.
// It also builds on a PC (tests/settings_test.cpp).
#pragma once

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "control.h"

// A number coming from the serial console, the browser or the cloud; a decimal comma is accepted.
// Garbage and empty text are rejected (toFloat would return 0, which could form a valid pair).
// Rules: surrounding spaces trimmed, ',' -> '.', strtof must consume the whole text.
inline bool parse_number(const char* s, size_t n, float& value) {
    while (n > 0 && isspace((unsigned char)*s)) {
        s++;
        n--;
    }
    while (n > 0 && isspace((unsigned char)s[n - 1])) n--;
    if (n == 0) return false;
    char stack[48];
    char* t = n < sizeof(stack) ? stack : (char*)malloc(n + 1);
    if (t == nullptr) return false;
    for (size_t i = 0; i < n; i++) t[i] = s[i] == ',' ? '.' : s[i];
    t[n] = '\0';
    char* stop = nullptr;
    value = strtof(t, &stop);
    bool ok = stop != nullptr && *stop == '\0';
    if (t != stack) free(t);
    return ok;
}

inline bool parse_seconds(const char* s, size_t n, uint16_t& value) {
    float v;
    if (!parse_number(s, n, v) || !(v >= 0.0f && v <= 65535.0f) || v != floorf(v)) return false;
    value = (uint16_t)v;
    return true;
}

// Where each field comes from: the form (an unticked checkbox is not sent) or the cloud JSON.
class FieldReader {
public:
    // checkbox ticked
    virtual bool checked(const char* name) = 0;
    // the text of the field, valid until the next call; missing = empty
    virtual void text(const char* name, const char*& s, size_t& n) = 0;

protected:
    ~FieldReader() = default;
};

// The fields of one control; prefix "c" (cool) or "h" (heat): p_enabled, p_fail, p_on, p_off,
// p_min_off.
inline bool control_from_fields(FieldReader& l, const char* p, Control& c) {
    char name[16];
    const char* s;
    size_t n;
    snprintf(name, sizeof(name), "%s_enabled", p);
    c.enabled = l.checked(name);
    snprintf(name, sizeof(name), "%s_fail", p);
    c.on_if_sensor_fails = l.checked(name);
    snprintf(name, sizeof(name), "%s_on", p);
    l.text(name, s, n);
    if (!parse_number(s, n, c.on_at)) return false;
    snprintf(name, sizeof(name), "%s_off", p);
    l.text(name, s, n);
    if (!parse_number(s, n, c.off_at)) return false;
    snprintf(name, sizeof(name), "%s_min_off", p);
    l.text(name, s, n);
    return parse_seconds(s, n, c.min_off_s);
}

// The candidate Config: the current one with both controls replaced by the fields. false = some
// field is not a number (the "r=number" of /config). It does not validate: that is up to
// config_validate, in config_apply.
inline bool config_from_fields(const Config& current, FieldReader& l, Config& updated) {
    updated = current;
    return control_from_fields(l, "c", updated.cool) && control_from_fields(l, "h", updated.heat);
}

// The code of each rejection, the same in the /config?r= redirect and in the cloud reply.
inline const char* reject_code(Reject r) {
    switch (r) {
        case Reject::none: return "ok";
        case Reject::cool_range: return "cool_range";
        case Reject::cool_order: return "cool_order";
        case Reject::heat_range: return "heat_range";
        case Reject::heat_order: return "heat_order";
        case Reject::min_off: return "min_off";
        case Reject::overlap: return "overlap";
        case Reject::both_on_fault: return "both_on_fault";
    }
    return "number";
}

// --- The cloud request: a flat JSON object, with the form's field names ---
//   {"c_enabled":true,"c_on":"28.0","c_off":"27.0","c_min_off":"60","c_fail":false,"h_enabled":...}
// Checkboxes come as true/false; numbers come as the text typed in the field (the same the POST
// sends: empty and garbage are rejected by the same rule) or as a JSON number.
// Nothing nested, no escapes in strings, a repeated key is rejected.
class JsonReader final : public FieldReader {
public:
    static const uint8_t FIELDS_MAX = 16;

    JsonReader(const char* json, size_t n) { valid_ = parse(json, n); }

    // the text was a flat object and every field read had the right type
    bool valid() const { return valid_ && !error_; }

    bool checked(const char* name) override {
        const Field* c = find(name);
        if (c == nullptr) return false;
        if (c->type != Type::boolean) {
            error_ = true;
            return false;
        }
        return c->n == 4;  // "true"
    }

    void text(const char* name, const char*& s, size_t& n) override {
        const Field* c = find(name);
        s = "";
        n = 0;
        if (c == nullptr) return;
        if (c->type != Type::text && c->type != Type::number) {
            error_ = true;
            return;
        }
        s = c->v;
        n = c->n;
    }

private:
    enum class Type : uint8_t { text, number, boolean, null };
    struct Field {
        const char* k;
        uint8_t kn;
        Type type;
        const char* v;
        uint16_t n;
    };
    Field fields_[FIELDS_MAX];
    uint8_t count_ = 0;
    bool valid_ = false;
    bool error_ = false;

    const Field* find(const char* name) const {
        size_t kn = strlen(name);
        for (uint8_t i = 0; i < count_; i++) {
            if (fields_[i].kn == kn && memcmp(fields_[i].k, name, kn) == 0) return &fields_[i];
        }
        return nullptr;
    }

    static void skip_spaces(const char*& p, const char* end) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    }

    // a string with no escapes; returns its contents
    static bool read_string(const char*& p, const char* end, const char*& s, size_t& n) {
        if (p >= end || *p != '"') return false;
        s = ++p;
        while (p < end && *p != '"') {
            if (*p == '\\' || (unsigned char)*p < 0x20) return false;
            p++;
        }
        if (p >= end) return false;
        n = (size_t)(p - s);
        p++;
        return true;
    }

    static bool match_literal(const char*& p, const char* end, const char* word) {
        size_t n = strlen(word);
        if ((size_t)(end - p) < n || memcmp(p, word, n) != 0) return false;
        p += n;
        return true;
    }

    bool parse(const char* p, size_t size) {
        const char* end = p + size;
        skip_spaces(p, end);
        if (p >= end || *p != '{') return false;
        p++;
        skip_spaces(p, end);
        if (p < end && *p == '}') {
            p++;
            skip_spaces(p, end);
            return p == end;
        }
        for (;;) {
            if (count_ >= FIELDS_MAX) return false;
            Field& c = fields_[count_];
            const char* k;
            size_t kn;
            if (!read_string(p, end, k, kn) || kn == 0 || kn > 32) return false;
            c.k = k;
            c.kn = (uint8_t)kn;
            for (uint8_t i = 0; i < count_; i++) {
                if (fields_[i].kn == kn && memcmp(fields_[i].k, k, kn) == 0) return false;
            }
            skip_spaces(p, end);
            if (p >= end || *p != ':') return false;
            p++;
            skip_spaces(p, end);
            if (p >= end) return false;
            const char* v = p;
            if (*p == '"') {
                size_t n;
                if (!read_string(p, end, v, n) || n > 64) return false;
                c.type = Type::text;
                c.v = v;
                c.n = (uint16_t)n;
            } else if (match_literal(p, end, "true") || match_literal(p, end, "false")) {
                c.type = Type::boolean;
                c.v = v;
                c.n = (uint16_t)(p - v);
            } else if (match_literal(p, end, "null")) {
                c.type = Type::null;
                c.v = v;
                c.n = 4;
            } else {
                while (p < end && (isdigit((unsigned char)*p) || *p == '-' || *p == '+' || *p == '.' || *p == 'e' ||
                                   *p == 'E')) {
                    p++;
                }
                if (p == v || p - v > 32) return false;
                c.type = Type::number;
                c.v = v;
                c.n = (uint16_t)(p - v);
            }
            count_++;
            skip_spaces(p, end);
            if (p >= end) return false;
            if (*p == '}') {
                p++;
                skip_spaces(p, end);
                return p == end;
            }
            if (*p != ',') return false;
            p++;
            skip_spaces(p, end);
        }
    }
};

// The cloud request -> the candidate Config. "ok": the candidate is in `updated` (config_validate
// still has to run, in config_apply); "number": some field is not a number (as in the POST);
// "invalid": the text is not the expected object. In the last two, nothing changes.
inline const char* config_from_json(const Config& current, const char* json, size_t n, Config& updated) {
    JsonReader fields(json, n);
    if (!fields.valid()) return "invalid";
    bool numbers = config_from_fields(current, fields, updated);
    if (!fields.valid()) return "invalid";  // a field with the wrong type
    return numbers ? "ok" : "number";
}
