#include "modes/cspro_mode.h"

#include <Arduino.h>
#include <Wire.h>
#include <string.h>
#include <util/atomic.h>

#include "moza/cspro_profile.h"
#include "moza/frame.h"
#include "moza/wheel_responder.h"

#ifndef BUFFER_LENGTH
#define BUFFER_LENGTH 32
#endif

namespace cspro {

namespace {

constexpr uint8_t kDefaultAddress = 0x20;
constexpr unsigned long kStatusIntervalMs = 10000;

// ---- state shared with the I2C interrupt handlers -------------------------

moza::Parser parser;
moza::WheelResponder responder(moza::csProProfile());

volatile uint8_t slaveAddress = kDefaultAddress;
volatile uint8_t idleByte = 0x00;
volatile bool respondEnabled = true;

// Reply bytes waiting for the base to read them (ISR-only access).
uint8_t txBuf[96];
uint8_t txLen = 0;

struct Counters {
    uint32_t writes, reads, frames, replies, errors;
};
Counters counters = {};

// ---- event log: written by the ISRs, printed by loop() --------------------

enum EventType : uint8_t {
    kWrite = 'W',   // base wrote bytes to us
    kRead = 'R',    // base read bytes from us
    kFrame = 'F',   // complete MOZA frame parsed: group, device, length, answered
    kError = 'X',   // 'C' bad checksum, 'L' bad length, 'Q' reply queue full
};

constexpr uint16_t kLogSize = 512;  // power of two
uint8_t logBuf[kLogSize];
volatile uint16_t logHead = 0;  // advanced only by the ISRs
volatile uint16_t logTail = 0;  // advanced only by loop()
volatile uint16_t droppedEvents = 0;

// ISR context. Commits the whole record at once so loop() never sees half of it.
void logEvent(uint8_t type, const uint8_t* data, uint8_t len) {
    const uint16_t used = (logHead - logTail) & (kLogSize - 1);
    if (kLogSize - 1 - used < (uint16_t)len + 6) {
        ++droppedEvents;
        return;
    }
    uint16_t h = logHead;
    auto put = [&](uint8_t b) {
        logBuf[h] = b;
        h = (h + 1) & (kLogSize - 1);
    };
    const uint32_t t = millis();
    put(type);
    put(len);
    put(t);
    put(t >> 8);
    put(t >> 16);
    put(t >> 24);
    for (uint8_t i = 0; i < len; ++i)
        put(data[i]);
    logHead = h;
}

void logError(uint8_t code) {
    ++counters.errors;
    logEvent(kError, &code, 1);
}

// ---- I2C handlers ----------------------------------------------------------

void handleFrame(const moza::Frame& request) {
    static moza::Frame reply;

    ++counters.frames;
    const bool answered = respondEnabled && responder.respond(request, reply);
    const uint8_t info[4] = {request.group, request.device, request.length, answered};
    logEvent(kFrame, info, sizeof(info));
    if (!answered)
        return;

    // Encode straight into the reply queue; 0 means it did not fit.
    const size_t n = moza::encode(reply.group, reply.device, reply.payload, reply.length,
                                  txBuf + txLen, sizeof(txBuf) - txLen);
    if (!n) {
        logError('Q');
        return;
    }
    txLen += n;
    ++counters.replies;
}

void onReceive(int) {
    uint8_t buf[BUFFER_LENGTH];
    uint8_t n = 0;
    while (Wire.available() && n < sizeof(buf))
        buf[n++] = Wire.read();

    ++counters.writes;
    logEvent(kWrite, buf, n);

    for (uint8_t i = 0; i < n; ++i) {
        switch (parser.feed(buf[i])) {
        case moza::Parser::Result::Frame:
            handleFrame(parser.frame());
            break;
        case moza::Parser::Result::BadChecksum:
            logError('C');
            break;
        case moza::Parser::Result::BadLength:
            logError('L');
            break;
        case moza::Parser::Result::Pending:
            break;
        }
    }
}

void onRequest() {
    uint8_t out[BUFFER_LENGTH];
    uint8_t n;
    if (txLen) {
        n = txLen < sizeof(out) ? txLen : sizeof(out);
        memcpy(out, txBuf, n);
        memmove(txBuf, txBuf + n, txLen - n);
        txLen -= n;
    } else {
        out[0] = idleByte;
        n = 1;
    }
    Wire.write(out, n);
    ++counters.reads;
    logEvent(kRead, out, n);
}

void startSlave(uint8_t address) {
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        slaveAddress = address;
        txLen = 0;
        parser.reset();
    }
    Wire.begin(address);
    Wire.onReceive(onReceive);
    Wire.onRequest(onRequest);
}

// ---- USB serial output -----------------------------------------------------

void printHex(uint8_t b) {
    if (b < 0x10)
        Serial.print('0');
    Serial.print(b, HEX);
}

uint8_t logRead(uint16_t& tail) {
    const uint8_t b = logBuf[tail];
    tail = (tail + 1) & (kLogSize - 1);
    return b;
}

void printEvent(uint8_t type, const uint8_t* data, uint8_t len, uint32_t t) {
    Serial.print('[');
    Serial.print(t);
    Serial.print(F("] "));
    switch (type) {
    case kWrite:
    case kRead:
        if (type == kWrite) Serial.print(F("W @")); else Serial.print(F("R @"));
        printHex(slaveAddress);
        if (type == kWrite) Serial.print(F(" <- ")); else Serial.print(F(" -> "));
        if (len == 0)
            Serial.print(F("(no data)"));
        for (uint8_t i = 0; i < len; ++i) {
            printHex(data[i]);
            Serial.print(' ');
        }
        break;
    case kFrame:
        Serial.print(F("frame grp="));
        printHex(data[0]);
        Serial.print(F(" dev="));
        printHex(data[1]);
        Serial.print(F(" n="));
        Serial.print(data[2]);
        if (data[3]) Serial.print(F(" -> answered")); else Serial.print(F(" -> not answered"));
        break;
    case kError:
        if (data[0] == 'C') Serial.print(F("bad checksum"));
        else if (data[0] == 'L') Serial.print(F("bad length"));
        else Serial.print(F("reply queue full"));
        break;
    default:
        Serial.print(F("? event"));
    }
    Serial.println();
}

void drainLog() {
    for (uint8_t budget = 8; budget; --budget) {
        uint16_t head;
        ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { head = logHead; }
        uint16_t tail = logTail;
        if (tail == head)
            return;
        const uint8_t type = logRead(tail);
        const uint8_t len = logRead(tail);
        uint32_t t = 0;
        for (uint8_t i = 0; i < 4; ++i)
            t |= (uint32_t)logRead(tail) << (8 * i);
        uint8_t data[BUFFER_LENGTH + 8];
        for (uint8_t i = 0; i < len; ++i) {
            const uint8_t b = logRead(tail);
            if (i < sizeof(data))
                data[i] = b;
        }
        ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { logTail = tail; }
        printEvent(type, data, len < sizeof(data) ? len : sizeof(data), t);
    }
}

void printStatus() {
    Counters c;
    uint16_t dropped;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        c = counters;
        dropped = droppedEvents;
    }
    Serial.print(F("# cspro addr=0x"));
    printHex(slaveAddress);
    Serial.print(F(" respond="));
    if (respondEnabled) Serial.print(F("on")); else Serial.print(F("off"));
    Serial.print(F(" idle=0x"));
    printHex(idleByte);
    Serial.print(F(" writes="));
    Serial.print(c.writes);
    Serial.print(F(" reads="));
    Serial.print(c.reads);
    Serial.print(F(" frames="));
    Serial.print(c.frames);
    Serial.print(F(" replies="));
    Serial.print(c.replies);
    Serial.print(F(" errors="));
    Serial.print(c.errors);
    Serial.print(F(" dropped-log="));
    Serial.println(dropped);
}

void printHelp() {
    Serial.println(F("# commands: a <hex> address | i <hex> idle byte | r 0|1 responder | s status | h help"));
}

// ---- USB serial commands ---------------------------------------------------

void runCommand(char* line) {
    while (*line == ' ')
        ++line;
    const char cmd = *line;
    char* arg = line + 1;
    const long value = strtol(arg, nullptr, 16);
    switch (cmd) {
    case 'a':
        if (value < 0x08 || value > 0x77) {
            Serial.println(F("# address must be 08..77"));
            return;
        }
        startSlave((uint8_t)value);
        printStatus();
        break;
    case 'i':
        idleByte = (uint8_t)value;
        printStatus();
        break;
    case 'r':
        respondEnabled = value != 0;
        printStatus();
        break;
    case 's':
        printStatus();
        break;
    case 'h':
    case '?':
        printHelp();
        break;
    default:
        break;
    }
}

void pollCommands() {
    static char line[24];
    static uint8_t len = 0;
    while (Serial.available()) {
        const char c = (char)Serial.read();
        if (c == '\r' || c == '\n') {
            line[len] = '\0';
            if (len)
                runCommand(line);
            len = 0;
        } else if (len < sizeof(line) - 1) {
            line[len++] = c;
        }
    }
}

unsigned long lastStatus = 0;

}  // namespace

void setup() {
    Serial.begin(115200);  // USB CDC; never wait for the host, the base may be the only power
    startSlave(kDefaultAddress);
}

void loop() {
    drainLog();
    pollCommands();
    const unsigned long now = millis();
    if (now - lastStatus >= kStatusIntervalMs) {
        lastStatus = now;
        printStatus();
    }
}

}  // namespace cspro
