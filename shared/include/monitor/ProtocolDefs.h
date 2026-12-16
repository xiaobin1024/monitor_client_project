#ifndef MONITOR_PROTOCOLDEFS_H
#define MONITOR_PROTOCOLDEFS_H

#include <cstdint>

namespace monitor {

// 帧头魔数 "MON1" = 0x4D4F4E31；当前协议版本 1
constexpr std::uint32_t FRAME_MAGIC       = 0x4D4F4E31u;
constexpr std::uint8_t  PROTOCOL_VERSION  = 1u;
constexpr std::size_t   FRAME_HEADER_SIZE = 18u; // magic(4)+version(1)+cmd(2)+deviceId(4)+channel(1)+seq(4)+payloadLen(2)
constexpr std::size_t   CHECKSUM_SIZE     = 2u;

// 结果码（ACK / 应答通用），契约 3.6
enum class ResultCode : std::uint8_t {
    Ok          = 0, // 成功
    NoDevice    = 1, // 设备不存在 / 未注册
    NoChannel   = 2, // 通道不存在
    BadParam    = 3, // 参数非法
    InternalErr = 4, // 平台内部错误
    BusyTimeout = 5, // 超时 / 忙（预留）
};

// 设备在线状态（契约 4.1 status）
enum class DeviceStatus : std::uint8_t {
    Offline = 0,
    Online  = 1,
};

// 帧源类型（契约 4.1 sourceType）
enum class SourceType : std::uint8_t {
    Virtual = 0,
    Camera  = 1,
    File    = 2,
};

// 告警类型（契约 4.3 type）
enum class AlertType : std::uint8_t {
    Offline   = 0, // 离线
    OverLimit = 1, // 越限
    Detect    = 2, // 侦测
};

// 告警级别（契约 4.3 level）
enum class AlertLevel : std::uint8_t {
    Low    = 0,
    Medium = 1,
    High   = 2,
};

// 告警确认状态（契约 4.3 status）
enum class AlertStatus : std::uint8_t {
    Pending = 0, // 待确认
    Acked   = 1, // 已确认
};

// 平台会话角色（契约接入层）：接入瞬间未定型，按首帧命令码判定。
enum class SessionRole : std::uint8_t {
    Unknown = 0, // 尚未收到可判定角色的首帧
    Device  = 1, // 采集端会话
    Client  = 2, // 查看端会话
};

} // namespace monitor

#endif // MONITOR_PROTOCOLDEFS_H
