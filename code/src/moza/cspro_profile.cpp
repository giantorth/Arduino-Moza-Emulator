#include "moza/cspro_profile.h"

// Values are the most common replies of real CS Pro wheels (model "W17") in
// the azom bug-report serial captures (46 bundles). The UID and serial number
// are deliberately fake; they are per-unit identifiers.

namespace moza {

namespace {

// group 0x40 read / 0x3F write families: {prefixLen, prefix, keyLen, valueLen, default}
const SettingSpec kSettings[] = {
    {1, {0x03}, 1, 1, {0x02}},              // paddles mode
    {1, {0x05}, 1, 1, {0x00}},              // stick mode
    {1, {0x09}, 1, 1, {0x1C}},              // clutch point
    {1, {0x0A}, 1, 1, {0x00}},              // knob mode (legacy)
    {1, {0x0B}, 1, 1, {0x01}},              // paddle adaptive mode
    {1, {0x18}, 0, 0, {}},                  // rpm-value thresholds: W17 answers reads empty
    {2, {0x1B, 0x03}, 3, 1, {0x50}},        // knob LED brightness
    {1, {0x1B}, 3, 1, {0x64}},              // RPM / button LED brightness
    {1, {0x1C}, 2, 1, {0x01}},              // LED group normal (telemetry) mode
    {1, {0x1D}, 2, 1, {0x01}},              // LED group standby mode
    {1, {0x1E}, 3, 2, {0x0B, 0xB8}},        // LED group standby interval [group][mode]
    {2, {0x1F, 0x03}, 4, 3, {0xD9, 0x0A, 0x4E}},  // knob LED colours
    {1, {0x1F}, 4, 3, {0x56, 0xF7, 0xFC}},  // RPM / button LED colours
    {1, {0x20}, 1, 1, {0x00}},              // sleep-light mode
    {1, {0x21}, 1, 2, {0x00, 0x01}},        // sleep timeout, BE u16 minutes
    {1, {0x22}, 2, 2, {0x03, 0x20}},        // sleep-light speed [mode], BE u16 ms
    {1, {0x24}, 4, 3, {0xFF, 0x2A, 0x2A}},  // sleep-light colour
    {1, {0x27}, 3, 3, {0xFF, 0xFF, 0xFF}},  // knob active colour
    {2, {0x28, 0x02}, 2, 2, {0x01, 0x01}},  // multi-function switch sides
    {1, {0x28}, 2, 2, {0x00, 0x01}},        // multi-function switch
    {1, {0x29}, 1, 1, {0x06}},
    {1, {0x2A}, 2, 1, {0x00}},              // rotary signal mode
};

// Live LED frames (colour chunks 0x19, bitmasks 0x1A) are never acked.
const uint8_t kSilentWrites[] = {0x19, 0x1A};

const WheelProfile kCsPro = {
    0x17,                     // device
    "W17",                    // model
    "RS21-W17-HW SM-C",       // hwVersion
    "U-V12",                  // hwRevision
    "RS21-W17-MC SW",         // swVersion
    "EMULATED-CSPRO-0",       // serialA (fake)
    "0000000000000001",       // serialB (fake)
    0x02,                     // protocolVersion
    {0x00, 0x01},             // presence
    {0x01, 0x02, 0x0C, 0x07},  // firmwareVersion
    {0x01, 0x02, 0x3F, 0x01},  // capabilities
    {'E', 'M', 'U', 'L', 'A', 'T', 'O', 'R', 0x00, 0x00, 0x00, 0x01},  // uid (fake)
    0x01,                     // id11Value
    kSettings,
    sizeof(kSettings) / sizeof(kSettings[0]),
    kSilentWrites,
    sizeof(kSilentWrites),
};

}  // namespace

const WheelProfile& csProProfile() { return kCsPro; }

}  // namespace moza
