#ifndef DEVICE_SIMULATOR_FRAME_SOURCE_FACTORY_H
#define DEVICE_SIMULATOR_FRAME_SOURCE_FACTORY_H

#include <cstdint>
#include <memory>

#include "monitor/ProtocolDefs.h"
#include "device_simulator/iframe_source.h"

class QObject;

namespace devsim {

// 装配层配置：描述一路帧源的身份、通道、帧率与源类型。
struct SourceConfig {
    std::uint32_t deviceId = 0;
    std::uint8_t  channel  = 0;
    std::uint16_t fps      = 0;
    monitor::SourceType type = monitor::SourceType::Virtual;
};

// 帧源轻量工厂（设计文档 1.3.1）：装配层唯一感知 CameraSource / VirtualSource
// 具体子类的位置；上层与 DeviceManager 只依赖 IFrameSource 接口，不直接 include 子类头。
// 外设可用性由 CameraSource 内部降级兜底，工厂不预判外设是否存在。
class FrameSourceFactory {
public:
    // 按 cfg.type 造帧源：Camera 造摄像头源；其余（Virtual 及尚未实现的 File）造虚拟源兜底。
    // 返回 unique_ptr 持有所有权；parent 预留，后续挂 Qt 对象树时再接入。
    static std::unique_ptr<IFrameSource> createSource(const SourceConfig& cfg,
                                                       QObject* parent = nullptr);
};

} // namespace devsim

#endif // DEVICE_SIMULATOR_FRAME_SOURCE_FACTORY_H
