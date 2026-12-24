// The password of the Wi-Fi portal: one per board, drawn on the first boot and kept in flash (main.cpp). With no
// Arduino dependency: it also builds on a PC (tests/settings_test.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Letters and digits without the ones that get confused (0/o, 1/l/i): 31 symbols, ~59 bits with 12 of them.
static const size_t PASSWORD_N = 12;
static const char PASSWORD_ALPHABET[] = "abcdefghjkmnpqrstuvwxyz23456789";
static const size_t PASSWORD_SYMBOLS = sizeof(PASSWORD_ALPHABET) - 1;

// bytes: PASSWORD_N random bytes, one symbol each (the bias of the remainder is 1 in 256 per symbol, which does not
// matter here). out: PASSWORD_N + 1.
inline void password_from(const uint8_t* bytes, char* out) {
    for (size_t i = 0; i < PASSWORD_N; i++) out[i] = PASSWORD_ALPHABET[bytes[i] % PASSWORD_SYMBOLS];
    out[PASSWORD_N] = '\0';
}

// Is the stored one usable? PASSWORD_N symbols of the alphabet and the end (a corrupted record draws a new one).
inline bool password_valid(const char* s) {
    for (size_t i = 0; i < PASSWORD_N; i++) {
        if (s[i] == '\0' || strchr(PASSWORD_ALPHABET, s[i]) == nullptr) return false;
    }
    return s[PASSWORD_N] == '\0';
}
