#ifndef DEVICE_SIMULATOR_IFRAME_SOURCE_H
#define DEVICE_SIMULATOR_IFRAME_SOURCE_H

#include <QImage>
#include <cstdint>

#include "monitor/ProtocolDefs.h"

namespace devsim {

// 帧源抽象接口（设计文档 1.1）：虚拟源 / 摄像头源 / 未来文件源实现同一接口，便于接入层替换。
// 纯虚接口，不继承 QObject，避免与实现类的 QObject 形成菱形继承。
class IFrameSource {
public:
    virtual ~IFrameSource() = default;

    // 打开 / 启动源；成功返回 true
    virtual bool start() = 0;

    // 停止并释放资源
    virtual void stop() = 0;

    // 取下一帧（深拷贝）；无有效帧返回空 QImage
    virtual QImage nextFrame() = 0;

    // 源类型
    virtual monitor::SourceType type() const = 0;

    // 源是否可用
    virtual bool isReady() const = 0;
};

} // namespace devsim

#endif // DEVICE_SIMULATOR_IFRAME_SOURCE_H
