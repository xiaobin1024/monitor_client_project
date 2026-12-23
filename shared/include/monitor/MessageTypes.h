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

// 回放分片内单帧（0x0111 片内帧序列元素）：时间戳 + 帧序号 + JPEG 字节。
struct PlaybackSegmentFrame {
    std::uint64_t ts      = 0;
    std::uint32_t frameSeq = 0;
    std::vector<std::uint8_t> jpeg;
};

// 回放片段下发载荷（0x0111）：一个片段按 60KB 上限拆成多条分片，
// 客户端按 recordId 归组、fragmentIndex 排序、fragmentCount 判断收齐。
// frames 为空表示该时间段无录像（空段，recordId=0）。
struct PlaybackSegmentPayload {
    std::uint32_t recordId       = 0;
    std::uint32_t deviceId      = 0;
    std::uint8_t  channel       = 0;
    std::uint64_t startTs       = 0;
    std::uint64_t endTs         = 0;
    std::uint16_t fragmentIndex = 0;  // 当前分片序号（从 0 起）
    std::uint16_t fragmentCount = 0;  // 总分片数
    std::uint32_t firstFrameSeq = 0;  // 本片起始帧序号
    std::vector<PlaybackSegmentFrame> frames;
};

} // namespace monitor

#endif // MONITOR_MESSAGETYPES_H
