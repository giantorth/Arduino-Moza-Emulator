#ifndef MOZA_WHEEL_RESPONDER_H
#define MOZA_WHEEL_RESPONDER_H

// Answers MOZA serial requests the way a wheel MCU does (identity probes,
// heartbeat, group 0x3F setting writes, group 0x40 setting reads). Display
// traffic (groups 0x41-0x43) is never answered, like a screenless wheel.
//
// Portable C++ (no Arduino headers) so it can be unit-tested on the host.

#include <stdint.h>

#include "moza/frame.h"

namespace moza {

// One family of group 0x3F/0x40 settings. A request whose payload starts with
// `prefix` is answered with its first `keyLen` bytes followed by a
// `valueLen`-byte value (last written value, else `def`).
struct SettingSpec {
    uint8_t prefixLen;  // 1 or 2
    uint8_t prefix[2];
    uint8_t keyLen;     // <= kMaxKey
    uint8_t valueLen;   // <= kMaxValue
    uint8_t def[3];
};

struct WheelProfile {
    uint8_t device;              // bus device id the wheel answers on (0x17)
    const char* model;           // group 0x07 cmd 01
    const char* hwVersion;       // group 0x08 cmd 01
    const char* hwRevision;      // group 0x08 cmd 02
    const char* swVersion;       // group 0x0F cmd 01
    const char* serialA;         // group 0x10 cmd 00
    const char* serialB;         // group 0x10 cmd 01
    uint8_t protocolVersion;     // group 0x02
    uint8_t presence[2];         // group 0x09
    uint8_t firmwareVersion[4];  // group 0x04
    uint8_t capabilities[4];     // group 0x05
    uint8_t uid[12];             // group 0x06
    uint8_t id11Value;           // group 0x11 cmd 04 -> [04, id11Value]
    const SettingSpec* settings;  // most specific prefix first
    uint8_t settingCount;
    const uint8_t* silentWriteCmds;  // 0x3F cmds never acked (live LED frames)
    uint8_t silentWriteCount;
};

class WheelResponder {
public:
    static constexpr uint8_t kMaxKey = 4;
    static constexpr uint8_t kMaxValue = 3;
    static constexpr uint8_t kCacheSize = 48;

    explicit WheelResponder(const WheelProfile& profile) : profile_(profile) {}

    // Fills `reply` and returns true when the wheel would answer `request`.
    bool respond(const Frame& request, Frame& reply);

    const WheelProfile& profile() const { return profile_; }

private:
    struct CacheEntry {
        uint8_t keyLen;
        uint8_t key[kMaxKey];
        uint8_t value[kMaxValue];
    };

    const SettingSpec* findSetting(const uint8_t* payload, uint8_t length) const;
    bool handleWrite(const Frame& request, Frame& reply);
    bool handleRead(const Frame& request, Frame& reply);
    void store(const uint8_t* key, uint8_t keyLen, const uint8_t* value, uint8_t valueLen);
    const uint8_t* lookup(const uint8_t* key, uint8_t keyLen) const;

    const WheelProfile& profile_;
    CacheEntry cache_[kCacheSize] = {};
    uint8_t cacheCount_ = 0;
    uint8_t cacheNext_ = 0;
};

}  // namespace moza

#endif
