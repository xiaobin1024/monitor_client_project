#include "device_simulator/virtual_source.h"

#include <QDateTime>
#include <QPainter>
#include <QVector>

namespace devsim {

namespace {
// 多路虚拟源配色板（按通道号循环取色），便于预览时区分不同通道，防串流核对。
const QVector<QColor>& channelPalette() {
    static const QVector<QColor> colors = {
        QColor(0x2E, 0x7D, 0x32), // 绿
        QColor(0x15, 0x65, 0xC0), // 蓝
        QColor(0xE6, 0x5C, 0x00), // 橙
        QColor(0x6A, 0x1B, 0x9A), // 紫
    };
    return colors;
}

constexpr int kFrameWidth  = 320;
constexpr int kFrameHeight = 240;
} // namespace

VirtualSource::VirtualSource(std::uint32_t deviceId, std::uint8_t channel,
                             std::uint16_t fps, QObject* /*parent*/)
    : m_deviceId(deviceId),
      m_channel(channel),
      m_fps(fps),
      m_color(channelPalette().at(channel % channelPalette().size())) {}

bool VirtualSource::start()
{
    m_running    = true;
    m_frameIndex = 0;
    return true; // 纯内存源恒可用
}

void VirtualSource::stop()
{
    m_running = false;
}

QImage VirtualSource::nextFrame()
{
    QImage image(kFrameWidth, kFrameHeight, QImage::Format_RGB888);
    image.fill(m_color);

    QPainter painter(&image);
    painter.setPen(Qt::white);
    QFont font = painter.font();
    font.setPointSize(14);
    painter.setFont(font);

    const qint64 tsMs = QDateTime::currentMSecsSinceEpoch();
    const QString ts  = QDateTime::fromMSecsSinceEpoch(tsMs).toString("HH:mm:ss.zzz");

    painter.drawText(12, 28, QString("Device %1  Ch %2").arg(m_deviceId).arg(m_channel));
    painter.drawText(12, 52, QString("Frame #%1  %2").arg(m_frameIndex).arg(ts));
    painter.end();

    ++m_frameIndex;
    return image;
}

monitor::SourceType VirtualSource::type() const
{
    return monitor::SourceType::Virtual;
}

bool VirtualSource::isReady() const
{
    return m_running;
}

void VirtualSource::setFps(std::uint16_t fps)
{
    m_fps = fps;
}

void VirtualSource::setChannelColor(std::uint8_t channel, const QColor& color)
{
    m_channel = channel;
    m_color   = color;
}

} // namespace devsim
