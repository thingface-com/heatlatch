// The language of the pages the board serves: English or Portuguese. Free of Arduino: it also
// builds on a PC (tests/control_test.cpp).
//
// Where the language comes from, in this order:
//   1. the language of the owner's ThingFace account, which the cloud sends to the board at each
//      connection (the board keeps the last one in flash, so it also holds with no cloud);
//   2. the browser's Accept-Language header, when the board has never heard from an owner;
//   3. English.
// The cloud page (web/index.html) does the same on its side with the account of whoever opened it.
// The serial console is always in English.
#pragma once

#include <stdint.h>

enum class Lang : uint8_t { en = 0, pt = 1 };

// A language tag ("pt", "pt-BR", "PT_br", "en-US") -> the language; anything that is not
// Portuguese is English. `found` (optional) says whether the tag was one of the two.
inline Lang lang_from_tag(const char* tag, bool* found = nullptr) {
    bool pt = false, en = false;
    if (tag != nullptr) {
        const char a = (char)(tag[0] | 0x20), b = tag[0] ? (char)(tag[1] | 0x20) : '\0';
        const char end = tag[0] && tag[1] ? tag[2] : '\0';
        const bool whole = end == '\0' || end == '-' || end == '_' || end == ',' || end == ';' || end == ' ';
        pt = whole && a == 'p' && b == 't';
        en = whole && a == 'e' && b == 'n';
    }
    if (found != nullptr) *found = pt || en;
    return pt ? Lang::pt : Lang::en;
}

// The first language of an Accept-Language header that is one of the two ("pt-BR,pt;q=0.9,en;q=0.8"
// -> pt; "fr-FR,fr;q=0.9,en;q=0.8" -> en); English when there is none. The order of the header is
// taken as the order of preference, which is how browsers send it.
inline Lang lang_from_accept_language(const char* header) {
    const char* p = header;
    while (p != nullptr && *p != '\0') {
        while (*p == ' ' || *p == ',') p++;
        bool found = false;
        const Lang l = lang_from_tag(p, &found);
        if (found) return l;
        while (*p != '\0' && *p != ',') p++;
    }
    return Lang::en;
}
