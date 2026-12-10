#ifndef MONITOR_FRAMEHEADER_H
#define MONITOR_FRAMEHEADER_H

#include <cstddef>
#include <cstdint>

namespace monitor {

// 帧头字段偏移（契约 2.1）
enum FrameOffset : std::size_t {
    OffMagic      = 0,  // magic    uint32  4
    OffVersion    = 4,  // version  uint8   1
    OffCmd        = 5,  // cmd      uint16  2
    OffDeviceId   = 7,  // deviceId uint32  4
    OffChannel    = 11, // channel  uint8   1
    OffSeq        = 12, // seq      uint32  4
    OffPayloadLen = 16, // payloadLen uint16 2
    OffPayload    = 18, // payload  bytes  N
};

// 解析出的帧头（不含载荷与校验字段）
struct FrameHeader {
    std::uint8_t  version    = 0;
    std::uint16_t cmd        = 0;
    std::uint32_t deviceId  = 0;
    std::uint8_t  channel    = 0;
    std::uint32_t seq        = 0;
    std::uint16_t payloadLen = 0;
};

} // namespace monitor

#endif // MONITOR_FRAMEHEADER_H
