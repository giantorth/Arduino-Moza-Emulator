#include "moza/frame.h"

namespace moza {

namespace {

uint8_t addWire(uint8_t sum, uint8_t value) {
    sum += value;
    if (value == kStart)
        sum += kStart;  // doubled on the wire
    return sum;
}

}  // namespace

uint8_t checksum(uint8_t group, uint8_t device, const uint8_t* payload, uint8_t length) {
    uint8_t sum = kMagic + kStart + length;
    sum = addWire(sum, group);
    sum = addWire(sum, device);
    for (uint8_t i = 0; i < length; ++i)
        sum = addWire(sum, payload[i]);
    return sum;
}

size_t encode(uint8_t group, uint8_t device, const uint8_t* payload, uint8_t length,
              uint8_t* out, size_t outCap) {
    if (length > kMaxPayload)
        return 0;

    size_t n = 0;
    bool ok = true;
    auto put = [&](uint8_t value, bool stuff) {
        if (n >= outCap) { ok = false; return; }
        out[n++] = value;
        if (stuff && value == kStart) {
            if (n >= outCap) { ok = false; return; }
            out[n++] = kStart;
        }
    };

    put(kStart, false);
    put(length, false);
    put(group, true);
    put(device, true);
    for (uint8_t i = 0; i < length; ++i)
        put(payload[i], true);
    put(checksum(group, device, payload, length), true);
    return ok ? n : 0;
}

void Parser::reset() {
    state_ = State::Hunt;
    escPending_ = false;
    index_ = 0;
    sum_ = 0;
}

Parser::Result Parser::feed(uint8_t byte) {
    switch (state_) {
    case State::Hunt:
        if (byte == kStart)
            state_ = State::Length;
        return Result::Pending;

    case State::Length:
        if (byte == kStart)
            return Result::Pending;  // run of start bytes: keep waiting for N
        if (byte > kMaxPayload) {
            state_ = State::Hunt;
            return Result::BadLength;
        }
        frame_.length = byte;
        index_ = 0;
        escPending_ = false;
        sum_ = kMagic + kStart + byte;
        state_ = State::Body;
        return Result::Pending;

    case State::Body:
    case State::Checksum:
        if (escPending_) {
            escPending_ = false;
            if (byte == kStart)
                return accept(kStart);  // 7E 7E = one data byte
            // The lone 0x7E was the start of a new frame; this byte is its N.
            state_ = State::Length;
            return feed(byte);
        }
        if (byte == kStart) {
            escPending_ = true;
            return Result::Pending;
        }
        return accept(byte);
    }
    return Result::Pending;
}

Parser::Result Parser::accept(uint8_t value) {
    if (state_ == State::Body) {
        if (index_ == 0)
            frame_.group = value;
        else if (index_ == 1)
            frame_.device = value;
        else
            frame_.payload[index_ - 2] = value;
        ++index_;
        sum_ = addWire(sum_, value);
        if (index_ == frame_.length + 2)
            state_ = State::Checksum;
        return Result::Pending;
    }

    state_ = State::Hunt;
    return value == sum_ ? Result::Frame : Result::BadChecksum;
}

}  // namespace moza
