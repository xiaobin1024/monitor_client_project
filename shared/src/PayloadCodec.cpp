#include "monitor/PayloadCodec.h"

#include <limits>

namespace monitor {

// ---------------- Device（契约 4.1） ----------------

std::vector<std::uint8_t> serializeDevice(const Device& d) {
    Writer w;
    w.putU32(d.deviceId);
    w.putString(d.name);
    w.putString(d.location);
    w.putString(d.ip);
    w.putU8(d.channel);
    w.putU8(static_cast<std::uint8_t>(d.status));
    w.putU16(d.fps);
    w.putU8(static_cast<std::uint8_t>(d.sourceType));
    w.putU64(d.lastHeartbeat);
    w.putU8(d.alarmFlag);
    return w.release();
}

bool parseDevice(Reader& r, Device& out) {
    std::uint8_t  v8  = 0;
    std::uint16_t v16 = 0;
    std::uint64_t v64 = 0;

    if (!r.readU32(out.deviceId)) return false;
    if (!r.readString(out.name)) return false;
    if (!r.readString(out.location)) return false;
    if (!r.readString(out.ip)) return false;
    if (!r.readU8(v8)) return false;
    out.channel = v8;
    if (!r.readU8(v8)) return false;
    out.status = static_cast<DeviceStatus>(v8);
    if (!r.readU16(v16)) return false;
    out.fps = v16;
    if (!r.readU8(v8)) return false;
    out.sourceType = static_cast<SourceType>(v8);
    if (!r.readU64(v64)) return false;
    out.lastHeartbeat = v64;
    if (!r.readU8(v8)) return false;
    out.alarmFlag = v8;
    return true;
}

// ---------------- Record（契约 4.2） ----------------

std::vector<std::uint8_t> serializeRecord(const Record& rec) {
    Writer w;
    w.putU32(rec.recordId);
    w.putU32(rec.deviceId);
    w.putU8(rec.channel);
    w.putU64(rec.startTs);
    w.putU64(rec.endTs);
    w.putString(rec.filePath);
    w.putU32(rec.frameCount);
    return w.release();
}

bool parseRecord(Reader& r, Record& out) {
    std::uint8_t  v8  = 0;
    std::uint32_t v32 = 0;
    std::uint64_t v64 = 0;

    if (!r.readU32(out.recordId)) return false;
    if (!r.readU32(out.deviceId)) return false;
    if (!r.readU8(v8)) return false;
    out.channel = v8;
    if (!r.readU64(v64)) return false;
    out.startTs = v64;
    if (!r.readU64(v64)) return false;
    out.endTs = v64;
    if (!r.readString(out.filePath)) return false;
    if (!r.readU32(v32)) return false;
    out.frameCount = v32;
    return true;
}

// ---------------- Alert（契约 4.3） ----------------

std::vector<std::uint8_t> serializeAlert(const Alert& a) {
    Writer w;
    w.putU32(a.alarmId);
    w.putU32(a.deviceId);
    w.putU8(a.channel);
    w.putU8(static_cast<std::uint8_t>(a.type));
    w.putU8(static_cast<std::uint8_t>(a.level));
    w.putU64(a.timestamp);
    w.putU8(static_cast<std::uint8_t>(a.status));
    w.putString(a.message);
    return w.release();
}

bool parseAlert(Reader& r, Alert& out) {
    std::uint8_t  v8  = 0;
    std::uint64_t v64 = 0;

    if (!r.readU32(out.alarmId)) return false;
    if (!r.readU32(out.deviceId)) return false;
    if (!r.readU8(v8)) return false;
    out.channel = v8;
    if (!r.readU8(v8)) return false;
    out.type = static_cast<AlertType>(v8);
    if (!r.readU8(v8)) return false;
    out.level = static_cast<AlertLevel>(v8);
    if (!r.readU64(v64)) return false;
    out.timestamp = v64;
    if (!r.readU8(v8)) return false;
    out.status = static_cast<AlertStatus>(v8);
    if (!r.readString(out.message)) return false;
    return true;
}

// ---------------- Config（契约 4.4） ----------------

std::vector<std::uint8_t> serializeConfig(const Config& c) {
    Writer w;
    w.putU32(c.deviceId);
    w.putU8(c.channel);
    w.putString(c.name);
    w.putU16(c.fps);
    w.putU16(c.threshold);
    w.putU8(c.enabled);
    return w.release();
}

bool parseConfig(Reader& r, Config& out) {
    std::uint8_t  v8  = 0;
    std::uint16_t v16 = 0;

    if (!r.readU32(out.deviceId)) return false;
    if (!r.readU8(v8)) return false;
    out.channel = v8;
    if (!r.readString(out.name)) return false;
    if (!r.readU16(v16)) return false;
    out.fps = v16;
    if (!r.readU16(v16)) return false;
    out.threshold = v16;
    if (!r.readU8(v8)) return false;
    out.enabled = v8;
    return true;
}

// ---------------- 心跳载荷 body ----------------

std::vector<std::uint8_t> serializeHeartbeat(const Device& d) {
    Writer w;
    w.putU8(static_cast<std::uint8_t>(d.status));
    w.putU16(d.fps);
    w.putU8(d.alarmFlag);
    w.putU64(d.lastHeartbeat);
    return w.release();
}

bool parseHeartbeat(Reader& r, Device& out) {
    std::uint8_t  v8  = 0;
    std::uint16_t v16 = 0;
    std::uint64_t v64 = 0;

    if (!r.readU8(v8)) return false;
    out.status = static_cast<DeviceStatus>(v8);
    if (!r.readU16(v16)) return false;
    out.fps = v16;
    if (!r.readU8(v8)) return false;
    out.alarmFlag = v8;
    if (!r.readU64(v64)) return false;
    out.lastHeartbeat = v64;
    return true;
}

// ---------------- 帧载荷 body ----------------

std::vector<std::uint8_t> serializeFramePayload(std::uint64_t ts, std::uint32_t frameSeq,
                                                const std::uint8_t* data, std::size_t len) {
    if (len > std::numeric_limits<std::uint16_t>::max()) {
        return {}; // 帧长超出 uint16 载荷上限，调用方应分包 / 降码流；本层不截断
    }
    Writer w;
    w.putU64(ts);
    w.putU32(frameSeq);
    w.putU16(static_cast<std::uint16_t>(len));
    w.putBytes(data, len);
    return w.release();
}

bool parseFramePayload(Reader& r, std::uint64_t& ts, std::uint32_t& frameSeq,
                       std::vector<std::uint8_t>& out) {
    std::uint16_t dataLen = 0;
    if (!r.readU64(ts)) return false;
    if (!r.readU32(frameSeq)) return false;
    if (!r.readU16(dataLen)) return false;
    if (!r.readBytes(out, dataLen)) return false;
    return true;
}

// ---------------- 指令 ACK 载荷 ----------------

std::vector<std::uint8_t> serializeAck(std::uint8_t resultCode, const std::string& message) {
    Writer w;
    w.putU8(resultCode);
    w.putString(message);
    return w.release();
}

bool parseAck(Reader& r, std::uint8_t& resultCode, std::string& message) {
    return r.readU8(resultCode) && r.readString(message);
}

// ---------------- 注册应答载荷 ----------------

std::vector<std::uint8_t> serializeRegisterAck(std::uint32_t deviceId, std::uint8_t resultCode) {
    Writer w;
    w.putU32(deviceId);
    w.putU8(resultCode);
    return w.release();
}

bool parseRegisterAck(Reader& r, std::uint32_t& deviceId, std::uint8_t& resultCode) {
    return r.readU32(deviceId) && r.readU8(resultCode);
}

// ---------------- 告警确认载荷（客户端→平台） ----------------

std::vector<std::uint8_t> serializeAlertAck(std::uint32_t alarmId, std::uint8_t status) {
    Writer w;
    w.putU32(alarmId);
    w.putU8(status);
    return w.release();
}

bool parseAlertAck(Reader& r, std::uint32_t& alarmId, std::uint8_t& status) {
    return r.readU32(alarmId) && r.readU8(status);
}

// ---------------- 目录列表载荷（DeviceListResp） ----------------

std::vector<std::uint8_t> serializeDeviceList(const std::vector<Device>& devices) {
    if (devices.size() > std::numeric_limits<std::uint16_t>::max()) {
        return {}; // 数量超出 u16 上限，本层不截断
    }
    Writer w;
    w.putU16(static_cast<std::uint16_t>(devices.size()));
    for (const auto& d : devices) {
        const auto bytes = serializeDevice(d);
        w.putBytes(bytes.data(), bytes.size());
    }
    return w.release();
}

bool parseDeviceList(Reader& r, std::vector<Device>& out) {
    out.clear();
    std::uint16_t count = 0;
    if (!r.readU16(count)) {
        return false;
    }
    out.reserve(count);
    for (std::uint16_t i = 0; i < count; ++i) {
        Device d;
        if (!parseDevice(r, d)) {
            return false;
        }
        out.push_back(std::move(d));
    }
    return true;
}

// ---------------- 回放查询载荷（客户端→平台 0x0110） ----------------

std::vector<std::uint8_t> serializePlaybackQuery(std::uint32_t deviceId, std::uint8_t channel,
                                                 std::uint64_t startTs, std::uint64_t endTs) {
    Writer w;
    w.putU32(deviceId);
    w.putU8(channel);
    w.putU64(startTs);
    w.putU64(endTs);
    return w.release();
}

bool parsePlaybackQuery(Reader& r, std::uint32_t& deviceId, std::uint8_t& channel,
                        std::uint64_t& startTs, std::uint64_t& endTs) {
    return r.readU32(deviceId) && r.readU8(channel) && r.readU64(startTs) && r.readU64(endTs);
}

// ---------------- 回放分片载荷（平台→客户端 0x0111） ----------------

std::vector<std::uint8_t> serializePlaybackSegment(const PlaybackSegmentPayload& seg) {
    if (seg.frames.size() > std::numeric_limits<std::uint16_t>::max()) {
        return {}; // 片内帧数超出 u16 上限，本层不截断
    }
    Writer w;
    w.putU32(seg.recordId);
    w.putU32(seg.deviceId);
    w.putU8(seg.channel);
    w.putU64(seg.startTs);
    w.putU64(seg.endTs);
    w.putU16(seg.fragmentIndex);
    w.putU16(seg.fragmentCount);
    w.putU32(seg.firstFrameSeq);
    w.putU16(static_cast<std::uint16_t>(seg.frames.size()));
    for (const auto& f : seg.frames) {
        if (f.jpeg.size() > std::numeric_limits<std::uint16_t>::max()) {
            return {}; // 单帧超出 u16 上限，不截断
        }
        w.putU64(f.ts);
        w.putU32(f.frameSeq);
        w.putU16(static_cast<std::uint16_t>(f.jpeg.size()));
        w.putBytes(f.jpeg.data(), f.jpeg.size());
    }
    return w.release();
}

bool parsePlaybackSegment(Reader& r, PlaybackSegmentPayload& out) {
    out.frames.clear();
    std::uint16_t frameCount = 0;

    if (!r.readU32(out.recordId)) return false;
    if (!r.readU32(out.deviceId)) return false;
    if (!r.readU8(out.channel)) return false;
    if (!r.readU64(out.startTs)) return false;
    if (!r.readU64(out.endTs)) return false;
    if (!r.readU16(out.fragmentIndex)) return false;
    if (!r.readU16(out.fragmentCount)) return false;
    if (!r.readU32(out.firstFrameSeq)) return false;
    if (!r.readU16(frameCount)) return false;

    out.frames.reserve(frameCount);
    for (std::uint16_t i = 0; i < frameCount; ++i) {
        PlaybackSegmentFrame f;
        std::uint16_t len = 0;
        if (!r.readU64(f.ts)) return false;
        if (!r.readU32(f.frameSeq)) return false;
        if (!r.readU16(len)) return false;
        if (!r.readBytes(f.jpeg, len)) return false;
        out.frames.push_back(std::move(f));
    }
    return true;
}

} // namespace monitor
