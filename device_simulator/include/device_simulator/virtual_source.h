#ifndef DEVICE_SIMULATOR_VIRTUAL_SOURCE_H
#define DEVICE_SIMULATOR_VIRTUAL_SOURCE_H

#include <QColor>
#include <QImage>
#include <cstdint>

#include "device_simulator/iframe_source.h"

class QObject;

namespace devsim {

// 程序化虚拟源（设计文档 1.2）：纯内存生成画面（通道号 / 时间戳 / 帧序号 / 配色），
// 每路独立配色 / 帧率 / 时序；无外设时兜底源。
class VirtualSource : public IFrameSource {
public:
    VirtualSource(std::uint32_t deviceId, std::uint8_t channel,
                  std::uint16_t fps, QObject* parent = nullptr);

    bool start() override;
    void stop() override;
    QImage nextFrame() override;
    monitor::SourceType type() const override;
    bool isReady() const override;

    void setFps(std::uint16_t fps);
    void setChannelColor(std::uint8_t channel, const QColor& color);

    // 只读访问器：供单测与调试观察当前帧序号，不参与业务逻辑
    std::uint64_t frameIndex() const { return m_frameIndex; }

private:
    std::uint32_t m_deviceId   = 0;
    std::uint8_t  m_channel    = 0;
    std::uint16_t m_fps        = 0;   // 标称帧率；节流节奏后续接入采集线程时实现
    QColor        m_color;
    bool          m_running    = false;
    std::uint64_t m_frameIndex = 0;
};

} // namespace devsim

#endif // DEVICE_SIMULATOR_VIRTUAL_SOURCE_H
