#include "device_simulator/device_session.h"

#include <QBuffer>
#include <QDateTime>
#include <QImageWriter>
#include <QDebug>

#include "device_simulator/frame_source_factory.h"

namespace devsim {

namespace {
constexpr std::uint16_t kDefaultFps = 10; // fps 缺失 / 为 0 时的兜底采集帧率
} // namespace

DeviceSession::DeviceSession(const SessionConfig& cfg, QObject* parent)
    : QObject(parent), m_cfg(cfg)
{
    connect(&m_reporter, &Reporter::registered, this, &DeviceSession::onRegistered);
    connect(&m_reporter, &Reporter::platformDisconnected, this, &DeviceSession::onPlatformDisconnected);
}

DeviceSession::~DeviceSession() = default;

void DeviceSession::start()
{
    // 1. 工厂造帧源并启动。
    SourceConfig srcCfg;
    srcCfg.deviceId = m_cfg.device.deviceId;
    srcCfg.channel  = m_cfg.device.channel;
    srcCfg.fps      = m_cfg.device.fps;
    srcCfg.type     = m_cfg.device.sourceType;
    m_source = FrameSourceFactory::createSource(srcCfg, this);

    if (!m_source || !m_source->start()) {
        qWarning("[DeviceSession] frame source unavailable, deviceId=%u", m_cfg.device.deviceId);
        return;
    }

    // 2. 登记本地设备表（与上报身份同一份 Device）。
    m_manager.addDevice(m_cfg.device);

    // 3. 缓存设备后连接平台；注册报文由 Reporter 连接成功后自动 / 主动发出。
    m_reporter.registerDevice(m_cfg.device);
    m_reporter.connectTo(m_cfg.host, m_cfg.port);
}

void DeviceSession::stop()
{
    stopCaptureTimer();
    m_streaming = false;
    if (m_source) {
        m_source->stop();
    }
    m_reporter.disconnectFrom();
}

void DeviceSession::onRegistered(quint32 /*deviceId*/, quint8 resultCode)
{
    if (resultCode == static_cast<quint8>(monitor::ResultCode::Ok)) {
        m_streaming = true;
        startCaptureTimer();
        emit online();
        return;
    }
    // 注册失败：不启动采集定时器，不上行帧。
    m_streaming = false;
    stopCaptureTimer();
    emit registerFailed(resultCode);
}

void DeviceSession::onPlatformDisconnected()
{
    stopCaptureTimer();
    m_streaming = false;
    emit offline();
}

void DeviceSession::onCaptureTimeout()
{
    if (!m_streaming || !m_source) {
        return;
    }

    const QImage frame = m_source->nextFrame();
    if (frame.isNull()) {
        return;
    }

    const QByteArray jpeg = encodeJpeg(frame);
    if (jpeg.isEmpty()) {
        return;
    }

    ++m_frameSeq;
    const qint64 ts = QDateTime::currentMSecsSinceEpoch();
    m_reporter.sendFrame(m_cfg.device.deviceId, m_cfg.device.channel, jpeg, ts, m_frameSeq);
}

void DeviceSession::startCaptureTimer()
{
    if (!m_captureTimer) {
        m_captureTimer = new QTimer(this);
        connect(m_captureTimer, &QTimer::timeout, this, &DeviceSession::onCaptureTimeout);
    }
    const std::uint16_t fps = m_cfg.device.fps > 0 ? m_cfg.device.fps : kDefaultFps;
    m_captureTimer->setInterval(static_cast<int>(1000 / fps));
    m_captureTimer->start();
}

void DeviceSession::stopCaptureTimer()
{
    if (m_captureTimer) {
        m_captureTimer->stop();
    }
}

QByteArray DeviceSession::encodeJpeg(const QImage& image) const
{
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, "JPG");
    writer.setQuality(static_cast<int>(m_cfg.jpegQuality));
    if (!writer.write(image)) {
        return {};
    }
    return buffer.data();
}

} // namespace devsim
