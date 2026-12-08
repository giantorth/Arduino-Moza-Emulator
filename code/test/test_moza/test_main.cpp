// Host tests for the MOZA frame layer and the CS Pro responder.
// Run with: pio test -e native
#include <string.h>
#include <unity.h>

#include "moza/cspro_profile.h"
#include "moza/frame.h"
#include "moza/wheel_responder.h"

using moza::Frame;
using moza::Parser;

void setUp() {}
void tearDown() {}

namespace {

// Feeds bytes; returns how many complete frames were seen (last one kept in out).
int feedAll(Parser& p, const uint8_t* bytes, size_t n, Frame* out = nullptr, int* bad = nullptr) {
    int frames = 0;
    for (size_t i = 0; i < n; ++i) {
        Parser::Result r = p.feed(bytes[i]);
        if (r == Parser::Result::Frame) {
            ++frames;
            if (out) *out = p.frame();
        } else if (r != Parser::Result::Pending && bad) {
            ++*bad;
        }
    }
    return frames;
}

Frame makeRequest(uint8_t group, uint8_t device, const uint8_t* payload, uint8_t length) {
    Frame f{};
    f.group = group;
    f.device = device;
    f.length = length;
    if (length) memcpy(f.payload, payload, length);
    return f;
}

void expectReply(moza::WheelResponder& r, uint8_t group, const uint8_t* req, uint8_t reqLen,
                 const uint8_t* expect, uint8_t expectLen) {
    Frame in = makeRequest(group, 0x17, req, reqLen);
    Frame out{};
    TEST_ASSERT_TRUE(r.respond(in, out));
    TEST_ASSERT_EQUAL_HEX8(group | 0x80, out.group);
    TEST_ASSERT_EQUAL_HEX8(0x71, out.device);
    TEST_ASSERT_EQUAL_UINT8(expectLen, out.length);
    if (expectLen) TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, out.payload, expectLen);
}

}  // namespace

// --- frame layer -----------------------------------------------------------

void test_checksum_matches_captured_frame() {
    const uint8_t pl[] = {0x01, 0x00, 0x00};  // captured: 7e 03 24 12 01 00 00 c5
    TEST_ASSERT_EQUAL_HEX8(0xC5, moza::checksum(0x24, 0x12, pl, 3));
}

void test_encode_stuffs_checksum_7e() {
    // azom wire/checksum.md example: checksum 0x7E is sent as 7E 7E.
    const uint8_t pl[] = {0x1A, 0x01, 0x3D, 0x3F, 0x00, 0x00};
    const uint8_t expect[] = {0x7E, 0x06, 0x3F, 0x17, 0x1A, 0x01, 0x3D, 0x3F, 0x00, 0x00, 0x7E, 0x7E};
    uint8_t out[32];
    size_t n = moza::encode(0x3F, 0x17, pl, sizeof(pl), out, sizeof(out));
    TEST_ASSERT_EQUAL_size_t(sizeof(expect), n);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, out, n);
}

void test_encode_stuffs_payload_7e() {
    const uint8_t pl[] = {0x1F, 0x00, 0xFF, 0x00, 0x7E, 0x10, 0x20};
    const uint8_t expect[] = {0x7E, 0x07, 0x3F, 0x17, 0x1F, 0x00, 0xFF, 0x00, 0x7E, 0x7E, 0x10, 0x20, 0x32};
    uint8_t out[32];
    size_t n = moza::encode(0x3F, 0x17, pl, sizeof(pl), out, sizeof(out));
    TEST_ASSERT_EQUAL_size_t(sizeof(expect), n);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, out, n);
}

void test_encode_rejects_small_buffer() {
    const uint8_t pl[] = {0x01};
    uint8_t out[4];
    TEST_ASSERT_EQUAL_size_t(0, moza::encode(0x07, 0x17, pl, 1, out, sizeof(out)));
}

void test_parser_unstuffs_payload_7e() {
    const uint8_t wire[] = {0x7E, 0x07, 0x3F, 0x17, 0x1F, 0x00, 0xFF, 0x00, 0x7E, 0x7E, 0x10, 0x20, 0x32};
    Parser p;
    Frame f{};
    TEST_ASSERT_EQUAL_INT(1, feedAll(p, wire, sizeof(wire), &f));
    const uint8_t expect[] = {0x1F, 0x00, 0xFF, 0x00, 0x7E, 0x10, 0x20};
    TEST_ASSERT_EQUAL_UINT8(7, f.length);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, f.payload, 7);
}

void test_parser_back_to_back_after_escaped_checksum() {
    // Three 0x7E in a row: escaped checksum, then the next frame's start.
    const uint8_t wire[] = {
        0x7E, 0x06, 0x3F, 0x17, 0x1A, 0x01, 0x3D, 0x3F, 0x00, 0x00, 0x7E, 0x7E,
        0x7E, 0x03, 0x24, 0x12, 0x01, 0x00, 0x00, 0xC5,
    };
    Parser p;
    Frame f{};
    int bad = 0;
    TEST_ASSERT_EQUAL_INT(2, feedAll(p, wire, sizeof(wire), &f, &bad));
    TEST_ASSERT_EQUAL_INT(0, bad);
    TEST_ASSERT_EQUAL_HEX8(0x24, f.group);
    TEST_ASSERT_EQUAL_HEX8(0x12, f.device);
}

void test_parser_zero_length_heartbeat() {
    uint8_t wire[8];
    size_t n = moza::encode(0x00, 0x17, nullptr, 0, wire, sizeof(wire));
    Parser p;
    Frame f{};
    TEST_ASSERT_EQUAL_INT(1, feedAll(p, wire, n, &f));
    TEST_ASSERT_EQUAL_HEX8(0x00, f.group);
    TEST_ASSERT_EQUAL_UINT8(0, f.length);
}

void test_parser_bad_checksum_then_resync() {
    const uint8_t wire[] = {
        0x55, 0xAA,                                      // junk
        0x7E, 0x03, 0x24, 0x12, 0x01, 0x00, 0x00, 0xC4,  // wrong checksum
        0x7E, 0x03, 0x24, 0x12, 0x01, 0x00, 0x00, 0xC5,  // good
    };
    Parser p;
    int bad = 0;
    TEST_ASSERT_EQUAL_INT(1, feedAll(p, wire, sizeof(wire), nullptr, &bad));
    TEST_ASSERT_EQUAL_INT(1, bad);
}

void test_parser_restarts_on_unescaped_start() {
    // Truncated frame interrupted by a new frame start.
    const uint8_t wire[] = {
        0x7E, 0x05, 0x40, 0x17, 0x1C,
        0x7E, 0x03, 0x24, 0x12, 0x01, 0x00, 0x00, 0xC5,
    };
    Parser p;
    Frame f{};
    TEST_ASSERT_EQUAL_INT(1, feedAll(p, wire, sizeof(wire), &f));
    TEST_ASSERT_EQUAL_HEX8(0x24, f.group);
}

void test_parser_rejects_oversize_length() {
    const uint8_t wire[] = {0x7E, 0x41};
    Parser p;
    int bad = 0;
    feedAll(p, wire, sizeof(wire), nullptr, &bad);
    TEST_ASSERT_EQUAL_INT(1, bad);
}

// --- CS Pro responder -------------------------------------------------------

void test_identity_model_reply_wire_bytes() {
    moza::WheelResponder r(moza::csProProfile());
    const uint8_t req[] = {0x01};
    Frame in = makeRequest(0x07, 0x17, req, 1);
    Frame out{};
    TEST_ASSERT_TRUE(r.respond(in, out));
    uint8_t wire[32];
    size_t n = moza::encode(out.group, out.device, out.payload, out.length, wire, sizeof(wire));
    const uint8_t expect[] = {0x7E, 0x11, 0x87, 0x71, 0x01, 0x57, 0x31, 0x37, 0x00, 0x00, 0x00,
                              0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x54};
    TEST_ASSERT_EQUAL_size_t(sizeof(expect), n);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, wire, n);
}

void test_identity_probes() {
    moza::WheelResponder r(moza::csProProfile());
    const uint8_t zero4[] = {0x00, 0x00, 0x00, 0x00};

    const uint8_t proto[] = {0x02};
    expectReply(r, 0x02, nullptr, 0, proto, 1);
    const uint8_t fw[] = {0x01, 0x02, 0x0C, 0x07};
    expectReply(r, 0x04, zero4, 4, fw, 4);
    const uint8_t caps[] = {0x01, 0x02, 0x3F, 0x01};
    expectReply(r, 0x05, zero4, 4, caps, 4);
    const uint8_t presence[] = {0x00, 0x01};
    expectReply(r, 0x09, nullptr, 0, presence, 2);
    const uint8_t id11req[] = {0x04};
    const uint8_t id11[] = {0x04, 0x01};
    expectReply(r, 0x11, id11req, 1, id11, 2);

    const uint8_t hwReq[] = {0x01};
    uint8_t hw[17] = {0x01};
    memcpy(hw + 1, "RS21-W17-HW SM-C", 16);  // exactly 16 chars, no terminator on the wire
    expectReply(r, 0x08, hwReq, 1, hw, 17);

    const uint8_t revReq[] = {0x02};
    uint8_t rev[17] = {0x02, 'U', '-', 'V', '1', '2'};
    expectReply(r, 0x08, revReq, 1, rev, 17);

    uint8_t sw[17] = {0x01};
    memcpy(sw + 1, "RS21-W17-MC SW", 14);
    expectReply(r, 0x0F, hwReq, 1, sw, 17);
}

void test_heartbeat_gets_empty_reply() {
    moza::WheelResponder r(moza::csProProfile());
    expectReply(r, 0x00, nullptr, 0, nullptr, 0);
}

void test_ignores_other_devices_and_display_groups() {
    moza::WheelResponder r(moza::csProProfile());
    Frame out{};
    const uint8_t req[] = {0x01};
    Frame toBase = makeRequest(0x07, 0x13, req, 1);
    TEST_ASSERT_FALSE(r.respond(toBase, out));
    const uint8_t keepalive[] = {0x00};
    Frame display = makeRequest(0x43, 0x17, keepalive, 1);
    TEST_ASSERT_FALSE(r.respond(display, out));
}

void test_live_led_frames_not_acked() {
    moza::WheelResponder r(moza::csProProfile());
    Frame out{};
    const uint8_t colours[] = {0x19, 0x00, 0x0F, 0x00, 0x00, 0x00};
    Frame a = makeRequest(0x3F, 0x17, colours, sizeof(colours));
    TEST_ASSERT_FALSE(r.respond(a, out));
    const uint8_t mask[] = {0x1A, 0x00, 0x00, 0x00};
    Frame b = makeRequest(0x3F, 0x17, mask, sizeof(mask));
    TEST_ASSERT_FALSE(r.respond(b, out));
    const uint8_t calib[] = {0x08, 0x02};
    Frame c = makeRequest(0x3F, 0x17, calib, sizeof(calib));
    TEST_ASSERT_FALSE(r.respond(c, out));
}

void test_reads_match_captured_shapes() {
    moza::WheelResponder r(moza::csProProfile());
    // Request -> reply pairs as seen from real CS Pro wheels.
    const uint8_t q1[] = {0x1F, 0x03, 0x01, 0x05, 0x00, 0x00, 0x00};
    const uint8_t a1[] = {0x1F, 0x03, 0x01, 0x05, 0xD9, 0x0A, 0x4E};
    expectReply(r, 0x40, q1, sizeof(q1), a1, sizeof(a1));
    const uint8_t q2[] = {0x1B, 0x03, 0xFF, 0x00};
    const uint8_t a2[] = {0x1B, 0x03, 0xFF, 0x50};
    expectReply(r, 0x40, q2, sizeof(q2), a2, sizeof(a2));
    const uint8_t q3[] = {0x05, 0x00, 0x00};  // reply shorter than request
    const uint8_t a3[] = {0x05, 0x00};
    expectReply(r, 0x40, q3, sizeof(q3), a3, sizeof(a3));
    const uint8_t q4[] = {0x28, 0x00, 0x00};  // reply longer than request
    const uint8_t a4[] = {0x28, 0x00, 0x00, 0x01};
    expectReply(r, 0x40, q4, sizeof(q4), a4, sizeof(a4));
    const uint8_t q5[] = {0x18, 0x00, 0x00, 0x00};  // answered with an empty payload
    expectReply(r, 0x40, q5, sizeof(q5), nullptr, 0);
    const uint8_t q6[] = {0x21, 0x00, 0x00};
    const uint8_t a6[] = {0x21, 0x00, 0x01};
    expectReply(r, 0x40, q6, sizeof(q6), a6, sizeof(a6));
}

void test_unknown_read_not_answered() {
    moza::WheelResponder r(moza::csProProfile());
    Frame out{};
    const uint8_t q[] = {0x77, 0x00};
    Frame f = makeRequest(0x40, 0x17, q, sizeof(q));
    TEST_ASSERT_FALSE(r.respond(f, out));
}

void test_write_is_echoed_and_read_back() {
    moza::WheelResponder r(moza::csProProfile());
    const uint8_t w[] = {0x1F, 0x03, 0x01, 0x05, 0x11, 0x22, 0x33};
    expectReply(r, 0x3F, w, sizeof(w), w, sizeof(w));
    const uint8_t q[] = {0x1F, 0x03, 0x01, 0x05, 0x00, 0x00, 0x00};
    expectReply(r, 0x40, q, sizeof(q), w, sizeof(w));
    // A neighbouring LED keeps its default.
    const uint8_t q2[] = {0x1F, 0x03, 0x01, 0x06, 0x00, 0x00, 0x00};
    const uint8_t a2[] = {0x1F, 0x03, 0x01, 0x06, 0xD9, 0x0A, 0x4E};
    expectReply(r, 0x40, q2, sizeof(q2), a2, sizeof(a2));
}

void test_write_cache_survives_overflow() {
    moza::WheelResponder r(moza::csProProfile());
    Frame out{};
    // Fill well past the cache size; the newest writes must still read back.
    for (int i = 0; i < moza::WheelResponder::kCacheSize + 10; ++i) {
        const uint8_t w[] = {0x1F, 0x03, 0x01, (uint8_t)i, (uint8_t)i, 0x00, 0x01};
        Frame f = makeRequest(0x3F, 0x17, w, sizeof(w));
        TEST_ASSERT_TRUE(r.respond(f, out));
    }
    const uint8_t last = moza::WheelResponder::kCacheSize + 9;
    const uint8_t q[] = {0x1F, 0x03, 0x01, last, 0x00, 0x00, 0x00};
    const uint8_t a[] = {0x1F, 0x03, 0x01, last, last, 0x00, 0x01};
    expectReply(r, 0x40, q, sizeof(q), a, sizeof(a));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_checksum_matches_captured_frame);
    RUN_TEST(test_encode_stuffs_checksum_7e);
    RUN_TEST(test_encode_stuffs_payload_7e);
    RUN_TEST(test_encode_rejects_small_buffer);
    RUN_TEST(test_parser_unstuffs_payload_7e);
    RUN_TEST(test_parser_back_to_back_after_escaped_checksum);
    RUN_TEST(test_parser_zero_length_heartbeat);
    RUN_TEST(test_parser_bad_checksum_then_resync);
    RUN_TEST(test_parser_restarts_on_unescaped_start);
    RUN_TEST(test_parser_rejects_oversize_length);
    RUN_TEST(test_identity_model_reply_wire_bytes);
    RUN_TEST(test_identity_probes);
    RUN_TEST(test_heartbeat_gets_empty_reply);
    RUN_TEST(test_ignores_other_devices_and_display_groups);
    RUN_TEST(test_live_led_frames_not_acked);
    RUN_TEST(test_reads_match_captured_shapes);
    RUN_TEST(test_unknown_read_not_answered);
    RUN_TEST(test_write_is_echoed_and_read_back);
    RUN_TEST(test_write_cache_survives_overflow);
    return UNITY_END();
}
