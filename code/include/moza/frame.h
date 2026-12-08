#ifndef MOZA_FRAME_H
#define MOZA_FRAME_H

// MOZA serial frame layer: 7E [N] [group] [device] [payload: N bytes] [checksum]
//
// Checksum = (0x0D + sum of every preceding byte) & 0xFF, where a 0x7E in
// group/device/payload counts twice because it is doubled on the wire. Any
// 0x7E after the length byte (body or checksum) is sent as 7E 7E.
// Reference: azom docs/protocol/wire/frame-format.md and checksum.md.
//
// Portable C++ (no Arduino headers) so it can be unit-tested on the host.

#include <stddef.h>
#include <stdint.h>

namespace moza {

constexpr uint8_t kStart = 0x7E;
constexpr uint8_t kMagic = 0x0D;
constexpr uint8_t kMaxPayload = 64;

struct Frame {
    uint8_t group;
    uint8_t device;
    uint8_t length;  // payload length (N)
    uint8_t payload[kMaxPayload];
};

inline uint8_t swapNibbles(uint8_t b) { return (uint8_t)((b << 4) | (b >> 4)); }

uint8_t checksum(uint8_t group, uint8_t device, const uint8_t* payload, uint8_t length);

// Writes the stuffed wire bytes of a frame to `out`. Returns the number of
// bytes written, or 0 if `length` is too large or `out` is too small.
size_t encode(uint8_t group, uint8_t device, const uint8_t* payload, uint8_t length,
              uint8_t* out, size_t outCap);

// Byte-at-a-time frame parser. Self-synchronising: junk before a 0x7E is
// skipped, and an unescaped 0x7E inside a frame restarts parsing there.
class Parser {
public:
    enum class Result : uint8_t { Pending, Frame, BadChecksum, BadLength };

    Result feed(uint8_t byte);
    const moza::Frame& frame() const { return frame_; }
    void reset();

private:
    enum class State : uint8_t { Hunt, Length, Body, Checksum };

    Result accept(uint8_t value);

    State state_ = State::Hunt;
    bool escPending_ = false;
    uint8_t index_ = 0;  // logical bytes of group/device/payload received
    uint8_t sum_ = 0;
    moza::Frame frame_{};
};

}  // namespace moza

#endif
