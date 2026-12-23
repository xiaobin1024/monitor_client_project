#ifndef MONITOR_PAYLOADCODEC_H
#define MONITOR_PAYLOADCODEC_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "monitor/Codec.h"
#include "monitor/MessageTypes.h"

namespace monitor {

// 结构体 ↔ 载荷字节转换（契约第四章字段顺序即字节排布顺序）。
// 纯标准库实现，不依赖 Qt；三端共用同一份定义。
// 解析侧 Reader 由调用方从载荷字节构造；任一字段越界读取即返回 false，不抛异常。

// Device（契约 4.1）
std::vector<std::uint8_t> serializeDevice(const Device& d);
bool parseDevice(Reader& r, Device& out);

// Record（契约 4.2）
std::vector<std::uint8_t> serializeRecord(const Record& r);
bool parseRecord(Reader& r, Record& out);

// Alert（契约 4.3）
std::vector<std::uint8_t> serializeAlert(const Alert& a);
bool parseAlert(Reader& r, Alert& out);

// Config（契约 4.4）
std::vector<std::uint8_t> serializeConfig(const Config& c);
bool parseConfig(Reader& r, Config& out);

// 心跳载荷 body（契约 3.2 / 第六章）：status + fps + alarmFlag + 时间戳；deviceId 见帧头。
std::vector<std::uint8_t> serializeHeartbeat(const Device& d);
bool parseHeartbeat(Reader& r, Device& out);

// 帧载荷 body：时间戳 + 帧序号 + 帧长 + MJPEG 字节；deviceId / channel / seq 见帧头。
std::vector<std::uint8_t> serializeFramePayload(std::uint64_t ts, std::uint32_t frameSeq,
                                               const std::uint8_t* data, std::size_t len);
bool parseFramePayload(Reader& r, std::uint64_t& ts, std::uint32_t& frameSeq,
                       std::vector<std::uint8_t>& out);

// 指令 ACK 载荷：结果码 + 可选消息；原请求 seq 回填帧头。
std::vector<std::uint8_t> serializeAck(std::uint8_t resultCode, const std::string& message);
bool parseAck(Reader& r, std::uint8_t& resultCode, std::string& message);

// 注册应答载荷：平台分配 / 确认的 deviceId + 结果码。
std::vector<std::uint8_t> serializeRegisterAck(std::uint32_t deviceId, std::uint8_t resultCode);
bool parseRegisterAck(Reader& r, std::uint32_t& deviceId, std::uint8_t& resultCode);

// 告警确认载荷（客户端→平台）：alarmId + 确认状态（AlertStatus 取值）。
std::vector<std::uint8_t> serializeAlertAck(std::uint32_t alarmId, std::uint8_t status);
bool parseAlertAck(Reader& r, std::uint32_t& alarmId, std::uint8_t& status);

// 目录列表载荷（DeviceListResp 应答）：u16 设备数量 + 逐台 Device 序列化。
std::vector<std::uint8_t> serializeDeviceList(const std::vector<Device>& devices);
bool parseDeviceList(Reader& r, std::vector<Device>& out);

// 回放查询载荷（客户端→平台 0x0110）：deviceId + channel + 起止时间。
std::vector<std::uint8_t> serializePlaybackQuery(std::uint32_t deviceId, std::uint8_t channel,
                                                 std::uint64_t startTs, std::uint64_t endTs);
bool parsePlaybackQuery(Reader& r, std::uint32_t& deviceId, std::uint8_t& channel,
                        std::uint64_t& startTs, std::uint64_t& endTs);

// 回放分片载荷（平台→客户端 0x0111）：分片头 + 片内帧序列。
std::vector<std::uint8_t> serializePlaybackSegment(const PlaybackSegmentPayload& seg);
bool parsePlaybackSegment(Reader& r, PlaybackSegmentPayload& out);

} // namespace monitor

#endif // MONITOR_PAYLOADCODEC_H
