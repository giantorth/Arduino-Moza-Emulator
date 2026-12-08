#include "moza/wheel_responder.h"

#include <string.h>

namespace moza {

namespace {

// Identity strings are 16-byte fields after the echoed cmd byte, null-padded.
void putString(Frame& out, uint8_t cmd, const char* text) {
    size_t n = text ? strlen(text) : 0;
    if (n > 16)
        n = 16;
    out.payload[0] = cmd;
    memcpy(out.payload + 1, text, n);
    memset(out.payload + 1 + n, 0, 16 - n);
    out.length = 17;
}

void putBytes(Frame& out, const uint8_t* bytes, uint8_t n) {
    memcpy(out.payload, bytes, n);
    out.length = n;
}

}  // namespace

bool WheelResponder::respond(const Frame& request, Frame& reply) {
    if (request.device != profile_.device)
        return false;

    reply.group = request.group | 0x80;
    reply.device = swapNibbles(request.device);
    reply.length = 0;
    const uint8_t cmd = request.length ? request.payload[0] : 0;

    switch (request.group) {
    case 0x00:  // heartbeat: empty reply
        return true;
    case 0x02:
        reply.payload[0] = profile_.protocolVersion;
        reply.length = 1;
        return true;
    case 0x04:
        putBytes(reply, profile_.firmwareVersion, 4);
        return true;
    case 0x05:
        putBytes(reply, profile_.capabilities, 4);
        return true;
    case 0x06:
        putBytes(reply, profile_.uid, 12);
        return true;
    case 0x07:
        if (cmd != 0x01)
            return false;
        putString(reply, cmd, profile_.model);
        return true;
    case 0x08:
        if (cmd == 0x01)
            putString(reply, cmd, profile_.hwVersion);
        else if (cmd == 0x02)
            putString(reply, cmd, profile_.hwRevision);
        else
            return false;
        return true;
    case 0x09:
        putBytes(reply, profile_.presence, 2);
        return true;
    case 0x0F:
        if (cmd != 0x01)
            return false;
        putString(reply, cmd, profile_.swVersion);
        return true;
    case 0x10:
        if (cmd == 0x00)
            putString(reply, cmd, profile_.serialA);
        else if (cmd == 0x01)
            putString(reply, cmd, profile_.serialB);
        else
            return false;
        return true;
    case 0x11:
        if (cmd != 0x04)
            return false;
        reply.payload[0] = cmd;
        reply.payload[1] = profile_.id11Value;
        reply.length = 2;
        return true;
    case 0x3F:
        return handleWrite(request, reply);
    case 0x40:
        return handleRead(request, reply);
    default:  // 0x41/0x42/0x43 display traffic and anything unknown
        return false;
    }
}

const SettingSpec* WheelResponder::findSetting(const uint8_t* payload, uint8_t length) const {
    for (uint8_t i = 0; i < profile_.settingCount; ++i) {
        const SettingSpec& s = profile_.settings[i];
        if (length >= s.prefixLen && memcmp(payload, s.prefix, s.prefixLen) == 0)
            return &s;
    }
    return nullptr;
}

bool WheelResponder::handleWrite(const Frame& request, Frame& reply) {
    if (request.length == 0)
        return false;
    const uint8_t cmd = request.payload[0];
    for (uint8_t i = 0; i < profile_.silentWriteCount; ++i)
        if (cmd == profile_.silentWriteCmds[i])
            return false;
    // Paddle calibration "08 02" is never acked by the wheel (azom wheel-0x17.md).
    if (request.length == 2 && cmd == 0x08 && request.payload[1] == 0x02)
        return false;

    const SettingSpec* s = findSetting(request.payload, request.length);
    if (s && s->keyLen > 0 && request.length >= s->keyLen + s->valueLen)
        store(request.payload, s->keyLen, request.payload + s->keyLen, s->valueLen);

    // Writes are acked by echoing the payload.
    putBytes(reply, request.payload, request.length);
    return true;
}

bool WheelResponder::handleRead(const Frame& request, Frame& reply) {
    const SettingSpec* s = findSetting(request.payload, request.length);
    if (!s || request.length < s->keyLen)
        return false;
    const uint8_t* value = lookup(request.payload, s->keyLen);
    if (!value)
        value = s->def;
    memcpy(reply.payload, request.payload, s->keyLen);
    memcpy(reply.payload + s->keyLen, value, s->valueLen);
    reply.length = s->keyLen + s->valueLen;
    return true;
}

void WheelResponder::store(const uint8_t* key, uint8_t keyLen, const uint8_t* value, uint8_t valueLen) {
    if (keyLen > kMaxKey || valueLen > kMaxValue)
        return;
    CacheEntry* slot = nullptr;
    for (uint8_t i = 0; i < cacheCount_; ++i) {
        if (cache_[i].keyLen == keyLen && memcmp(cache_[i].key, key, keyLen) == 0) {
            slot = &cache_[i];
            break;
        }
    }
    if (!slot) {
        if (cacheCount_ < kCacheSize) {
            slot = &cache_[cacheCount_++];
        } else {  // full: overwrite round-robin
            slot = &cache_[cacheNext_];
            cacheNext_ = (uint8_t)((cacheNext_ + 1) % kCacheSize);
        }
        slot->keyLen = keyLen;
        memcpy(slot->key, key, keyLen);
    }
    memcpy(slot->value, value, valueLen);
}

const uint8_t* WheelResponder::lookup(const uint8_t* key, uint8_t keyLen) const {
    for (uint8_t i = 0; i < cacheCount_; ++i)
        if (cache_[i].keyLen == keyLen && memcmp(cache_[i].key, key, keyLen) == 0)
            return cache_[i].value;
    return nullptr;
}

}  // namespace moza
