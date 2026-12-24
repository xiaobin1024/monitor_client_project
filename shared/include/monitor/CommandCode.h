#ifndef MONITOR_COMMANDCODE_H
#define MONITOR_COMMANDCODE_H

#include <cstdint>

namespace monitor {

// 命令码，契约第三章。
// 0x00xx 采集端 ↔ 平台；0x01xx 平台 ↔ 客户端。
// 枚举注释标注方向；ACK 类报文 seq 回填对应请求的 seq。
enum class Cmd : std::uint16_t {
    // 采集端 → 平台
    DeviceRegister = 0x0001, // 设备注册（采集端→平台）
    RegisterAck    = 0x0002, // 注册应答（平台→采集端）
    Heartbeat      = 0x0003, // 心跳（采集端→平台）
    FrameReport    = 0x0010, // 帧上报（采集端→平台）
    SegmentReport  = 0x0011, // 片段上报（采集端→平台）
    AlertReport    = 0x0012, // 告警上报（采集端→平台）
    CmdAck         = 0x0020, // 指令 ACK（采集端→平台）
    CmdPush        = 0x0121, // 配置 / 指令下发（平台→采集端）

    // 客户端 → 平台
    DeviceListQuery = 0x0100, // 目录查询
    Subscribe       = 0x0102, // 通道订阅
    Unsubscribe     = 0x0103, // 取消订阅
    PlaybackQuery   = 0x0110, // 回放请求
    AlertAck        = 0x0113, // 告警确认
    ConfigApply     = 0x0120, // 配置下发（客户端→平台，平台转 0x0121 到采集端）

    // 平台 → 客户端
    DeviceListResp  = 0x0101, // 目录应答
    FrameDispatch   = 0x0104, // 帧下发
    PlaybackSegment = 0x0111, // 回放片段下发
    AlertDispatch   = 0x0112, // 告警下发
    ConfigAck       = 0x0122, // 配置下发应答（平台→客户端，seq 回填 0x0120 请求序号）
};

} // namespace monitor

#endif // MONITOR_COMMANDCODE_H
