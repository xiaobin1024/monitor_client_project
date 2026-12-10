#include "monitor/FrameCodec.h"

#include <cstring>
#include <limits>

#include "monitor/Codec.h"
#include "monitor/Crc16.h"
#include "monitor/FrameHeader.h"
#include "monitor/ProtocolDefs.h"

namespace monitor {

namespace {

// 判断 p 处 4 字节是否为帧头魔数（大端 "MON1"）
bool magicMatch(const std::uint8_t* p) {
    return p[0] == 0x4D && p[1] == 0x4F && p[2] == 0x4E && p[3] == 0x31;
}

} // namespace

std::vector<std::uint8_t> encodeFrame(std::uint16_t cmd,
                                      std::uint32_t deviceId,
                                      std::uint8_t channel,
                                      std::uint32_t seq,
                                      const std::vector<std::uint8_t>& payload) {
    if (payload.size() > std::numeric_limits<std::uint16_t>::max()) {
        return {}; // 载荷超出长度前缀上限
    }

    Writer w;
    w.putU32(FRAME_MAGIC);
    w.putU8(PROTOCOL_VERSION);
    w.putU16(cmd);
    w.putU32(deviceId);
    w.putU8(channel);
    w.putU32(seq);
    w.putU16(static_cast<std::uint16_t>(payload.size()));
    w.putBytes(payload.data(), payload.size());

    const std::uint16_t crc = crc16Ccitt(w.bytes().data(), w.bytes().size());
    w.putU16(crc);

    return w.release();
}

// ---------------- FrameReassembler ----------------

void FrameReassembler::feed(const std::uint8_t* data, std::size_t len) {
    if (len == 0 || data == nullptr) {
        return;
    }
    m_buf.insert(m_buf.end(), data, data + len);
}

bool FrameReassembler::pollFrame(DecodedFrame& out) {
    while (!m_buf.empty()) {
        const ParseResult r = tryParse(out);
        if (r == ParseResult::GotFrame) {
            return true;
        }
        if (r == ParseResult::NeedMore) {
            return false; // 半包，保留缓冲等待下次 feed
        }
        // Dropped：坏帧已移除，继续尝试缓冲中的下一帧
    }
    return false;
}

void FrameReassembler::reset() {
    m_buf.clear();
    m_dropped = 0;
}

FrameReassembler::ParseResult FrameReassembler::tryParse(DecodedFrame& out) {
    // 1. 定位魔数：丢弃前导残字节；找不到则清空缓冲
    std::size_t magicPos = 0;
    while (magicPos + 4 <= m_buf.size() && !magicMatch(m_buf.data() + magicPos)) {
        ++magicPos;
    }
    if (magicPos + 4 > m_buf.size()) {
        m_dropped += m_buf.size();
        m_buf.clear();
        return ParseResult::Dropped;
    }
    if (magicPos > 0) {
        m_dropped += magicPos;
        m_buf.erase(m_buf.begin(), m_buf.begin() + static_cast<std::ptrdiff_t>(magicPos));
    }

    // 2. 帧头不足 18 字节，半包，等待下次数据
    if (m_buf.size() < FRAME_HEADER_SIZE) {
        return ParseResult::NeedMore;
    }

    Reader rd(m_buf.data(), m_buf.size());
    std::uint32_t magic = 0;
    std::uint8_t  version = 0;
    std::uint16_t cmd = 0;
    std::uint32_t deviceId = 0;
    std::uint8_t  channel = 0;
    std::uint32_t seq = 0;
    std::uint16_t payloadLen = 0;

    if (!rd.readU32(magic) || !rd.readU8(version) || !rd.readU16(cmd) ||
        !rd.readU32(deviceId) || !rd.readU8(channel) || !rd.readU32(seq) ||
        !rd.readU16(payloadLen)) {
        return ParseResult::NeedMore; // 帧头读取越界，理论上前一步已拦截
    }

    const std::size_t total = FRAME_HEADER_SIZE + payloadLen + CHECKSUM_SIZE;

    // 3. 版本不符：按整帧丢弃（坏帧）
    if (version != PROTOCOL_VERSION) {
        if (m_buf.size() < total) {
            // 版本不符但整帧未到齐：保留等待，避免误切后续字节
            return ParseResult::NeedMore;
        }
        m_dropped++;
        m_buf.erase(m_buf.begin(), m_buf.begin() + static_cast<std::ptrdiff_t>(total));
        return ParseResult::Dropped;
    }

    // 4. 整帧未到齐：半包
    if (m_buf.size() < total) {
        return ParseResult::NeedMore;
    }

    // 5. CRC 校验：覆盖帧头到载荷末尾（不含校验字段本身）
    const std::size_t covered = FRAME_HEADER_SIZE + payloadLen;
    const std::uint16_t expectCrc = crc16Ccitt(m_buf.data(), covered);
    std::uint16_t actualCrc = 0;
    {
        Reader crcRd(m_buf.data() + covered, CHECKSUM_SIZE);
        crcRd.readU16(actualCrc);
    }

    if (expectCrc != actualCrc) {
        m_dropped++;
        m_buf.erase(m_buf.begin(), m_buf.begin() + static_cast<std::ptrdiff_t>(total));
        return ParseResult::Dropped;
    }

    // 6. 校验通过：取出载荷并移除整帧
    out.cmd = cmd;
    out.deviceId = deviceId;
    out.channel = channel;
    out.seq = seq;
    out.payload.assign(m_buf.begin() + static_cast<std::ptrdiff_t>(FRAME_HEADER_SIZE),
                       m_buf.begin() + static_cast<std::ptrdiff_t>(FRAME_HEADER_SIZE + payloadLen));

    m_buf.erase(m_buf.begin(), m_buf.begin() + static_cast<std::ptrdiff_t>(total));
    return ParseResult::GotFrame;
}

} // namespace monitor
