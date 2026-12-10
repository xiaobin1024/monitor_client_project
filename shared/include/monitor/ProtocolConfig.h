#ifndef MONITOR_PROTOCOLCONFIG_H
#define MONITOR_PROTOCOLCONFIG_H

#include <cstdint>

namespace monitor {

// 心跳与离线判定（契约第五章）
constexpr std::uint32_t HEARTBEAT_INTERVAL_MS = 5000u;  // 采集端心跳间隔
constexpr std::uint32_t HEARTBEAT_TIMEOUT_MS = 15000u; // 超时未收到心跳判离线

// 配置 / 指令下行：超时重发
constexpr std::uint8_t  CMD_RETRY_MAX         = 3u;
constexpr std::uint32_t CMD_RETRY_INTERVAL_MS = 3000u;

// 序号 0 保留；连接内自增序号从 1 起（契约通用约定）
constexpr std::uint32_t SEQ_INVALID = 0u;

} // namespace monitor

#endif // MONITOR_PROTOCOLCONFIG_H
