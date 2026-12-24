// Splits what comes from the serial port between the console and Improv Serial (improv-wifi.com/serial), with no Arduino
// dependency: it also builds on a PC (tests/settings_test.cpp).
//
// Improv is how a browser gives the board its Wi-Fi over the cable. Its packets are binary, share the port with the
// console and carry the network's name and password, so none of their bytes may reach the console: a password with a line
// break around it would otherwise be a command, and "portal" is one. A packet is taken only at the start of a line and is
// handed over whole; one that stalls or is too long is dropped whole.
//   "IMPROV" | version | type | length | data | checksum
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

class SerialSplitter {
public:
    // the biggest packet a browser sends: the Wi-Fi command, with a 32-byte name and a 63-byte password
    static const size_t PACKET_MAX = 9 + 2 + 1 + 32 + 1 + 63 + 1;
    static const uint32_t STALL_MS = 500;

    enum class Take : uint8_t {
        console,  // the byte is the console's
        held,     // it is of a packet that is not complete yet, or of one being dropped
        packet    // it completed a packet: packet() and size()
    };

    // at_line_start: the console has nothing typed yet.
    Take feed(uint8_t b, bool at_line_start) {
        waiting_ = false;
        if (skip_ > 0) {
            skip_--;
            return Take::held;
        }
        if (n_ == 0 && !at_line_start) return Take::console;
        if (n_ < HEAD && b != (uint8_t) "IMPROV"[n_]) {
            // not a packet: what was held is lost to the console ("I" to "IMPRO" starts no command), this byte is not
            reset();
            return Take::console;
        }
        buffer_[n_++] = b;
        if (n_ < HEAD + 3) return Take::held;
        size_t total = HEAD + 3 + (size_t)buffer_[HEAD + 2] + 1;
        if (total > PACKET_MAX) {
            skip_ = total - n_;
            n_ = 0;
            return Take::held;
        }
        if (n_ < total) return Take::held;
        size_ = n_;
        n_ = 0;
        return Take::packet;
    }

    // The port is empty. A packet cut in the middle is dropped after STALL_MS of an empty port, not of the clock alone:
    // loop() may be held for longer than that with the rest of the packet already waiting in the port.
    void idle(uint32_t now) {
        if (n_ == 0 && skip_ == 0) return;
        if (!waiting_) {
            waiting_ = true;
            waiting_since_ = now;
        } else if (now - waiting_since_ > STALL_MS) {
            reset();
        }
    }

    const uint8_t* packet() const { return buffer_; }
    size_t size() const { return size_; }
    // the command of a complete packet (type 0x03), 0 for another type
    uint8_t command() const { return size_ > HEAD + 3 && buffer_[HEAD + 1] == 0x03 ? buffer_[HEAD + 3] : 0; }
    // the password does not stay in RAM
    void wipe() {
        memset(buffer_, 0, sizeof(buffer_));
        size_ = 0;
    }

private:
    static const size_t HEAD = 6;
    void reset() {
        n_ = 0;
        skip_ = 0;
        waiting_ = false;
    }

    uint8_t buffer_[PACKET_MAX] = {};
    size_t n_ = 0;
    size_t skip_ = 0;
    size_t size_ = 0;
    bool waiting_ = false;
    uint32_t waiting_since_ = 0;
};
