#ifndef MONITOR_MESSAGETYPES_H
#define MONITOR_MESSAGETYPES_H

#include <cstdint>
#include <string>

#include "monitor/ProtocolDefs.h"

namespace monitor {

// 设备（契约 4.1）。字段顺序即载荷字节排布顺序，三端共用同一定义。
struct Device {
    std::uint32_t deviceId     = 0;   // 设备唯一标识
    std::string   name;               // 设备名称（长度前缀 + UTF-8）
    std::string   location;           // 位置标识
    std::string   ip;                 // 虚拟 IP / 来源地址（点分十进制）
    std::uint8_t  channel      = 0;   // 通道号
    DeviceStatus  status       = DeviceStatus::Offline;
    std::uint16_t fps          = 0;   // 标称帧率
    SourceType    sourceType   = SourceType::Virtual;
    std::uint64_t lastHeartbeat = 0;   // 最后心跳时间戳（ms，UTC）
    std::uint8_t  alarmFlag    = 0;   // 0 无未确认告警 / 1 有
};

// 录像索引（契约 4.2）
struct Record {
    std::uint32_t recordId   = 0;
    std::uint32_t deviceId   = 0;
    std::uint8_t  channel   = 0;
    std::uint64_t startTs    = 0;      // 片段起始时间（ms，UTC）
    std::uint64_t endTs      = 0;      // 片段结束时间（ms，UTC）
    std::string   filePath;            // 落盘位置 / 索引定位
    std::uint32_t frameCount = 0;      // 片段帧数
};

// 告警（契约 4.3）
struct Alert {
    std::uint32_t alarmId   = 0;
    std::uint32_t deviceId = 0;
    std::uint8_t  channel  = 0;
    AlertType     type     = AlertType::Offline;
    AlertLevel    level    = AlertLevel::Low;
    std::uint64_t timestamp = 0;       // 发生时间（ms，UTC）
    AlertStatus   status   = AlertStatus::Pending;
    std::string   message;             // 告警描述
};

// 配置（契约 4.4）
struct Config {
    std::uint32_t deviceId  = 0;
    std::uint8_t  channel  = 0;
    std::string   name;               // 通道名
    std::uint16_t fps      = 0;       // 目标帧率
    std::uint16_t threshold = 0;      // 告警阈值（按告警类型解释）
    std::uint8_t  enabled  = 0;       // 采集开关：0 关 / 1 开
};

} // namespace monitor

#endif // MONITOR_MESSAGETYPES_H
