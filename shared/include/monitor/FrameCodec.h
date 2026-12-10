#ifndef MONITOR_FRAMECODEC_H
#define MONITOR_FRAMECODEC_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace monitor {

// 解析出的一帧（帧头字段 + 载荷字节）
struct DecodedFrame {
    std::uint16_t cmd       = 0;
    std::uint32_t deviceId  = 0;
    std::uint8_t  channel    = 0;
    std::uint32_t seq       = 0;
    std::vector<std::uint8_t> payload;
};

// 编码一帧（大端帧头 + 载荷 + CRC16-CCITT 校验）。
// 载荷超过 uint16 长度上限时返回空 vector。
std::vector<std::uint8_t> encodeFrame(std::uint16_t cmd,
                                      std::uint32_t deviceId,
                                      std::uint8_t channel,
                                      std::uint32_t seq,
                                      const std::vector<std::uint8_t>& payload);

// 拆包器：在连续字节流上处理半包 / 粘包 / 残字节；
// 魔数定位失败、版本不符、payloadLen 越界、CRC 校验失败的帧丢弃并计入 droppedFrames。
class FrameReassembler {
public:
    void feed(const std::uint8_t* data, std::size_t len);

    // 取出下一完整帧；缓冲中暂无完整帧返回 false。
    bool pollFrame(DecodedFrame& out);

    // 被丢弃的坏帧 / 残字节计数。
    std::size_t droppedFrames() const { return m_dropped; }

    void reset();

private:
    enum class ParseResult { GotFrame, NeedMore, Dropped };

    // 尝试从缓冲头部解析一帧：
    // GotFrame  成功填 out 并移除已消费字节；
    // NeedMore  数据不足，保留缓冲等待下次 feed；
    // Dropped   坏帧已移除并计 dropped，可继续尝试下一帧。
    ParseResult tryParse(DecodedFrame& out);

    std::vector<std::uint8_t> m_buf;
    std::size_t m_dropped = 0;
};

} // namespace monitor

#endif // MONITOR_FRAMECODEC_H
