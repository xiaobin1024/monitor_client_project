#include "device_simulator/camera_source.h"

#include "device_simulator/virtual_source.h"

#include <QCamera>
#include <QCameraDevice>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QMutexLocker>
#include <QStringList>
#include <QVideoFrame>
#include <QVideoFrameFormat>
#include <QVideoSink>
#include <QDebug>

namespace devsim {

CameraSource::CameraSource(std::uint32_t deviceId, std::uint8_t channel,
                           std::uint16_t fps, QObject* parent)
    : QObject(parent)
    , m_deviceId(deviceId)
    , m_channel(channel)
    , m_fps(fps)
{
}

CameraSource::~CameraSource()
{
    stop();
}

bool CameraSource::start()
{
    if (m_running)
        return true;

    const auto inputs = QMediaDevices::videoInputs();
    if (inputs.isEmpty())
    {
        enterDegraded(QStringLiteral("no camera found"));
        return true;
    }

    const QCameraDevice device = QMediaDevices::defaultVideoInput();
    if (device.isNull())
    {
        enterDegraded(QStringLiteral("no default camera"));
        return true;
    }

    m_camera  = new QCamera(device, this);
    m_session = new QMediaCaptureSession(this);
    m_sink    = new QVideoSink(this);

    m_session->setCamera(m_camera);
    m_session->setVideoSink(m_sink);

    connect(m_sink, &QVideoSink::videoFrameChanged,
            this, &CameraSource::onFrameChanged);
    connect(m_camera, &QCamera::errorOccurred, this,
            [this](QCamera::Error /*error*/, const QString& errorString)
    {
        // 异步错误可能早于 m_running 置位到达，故只看降级标志，避免被运行态拦住；
        // 已降级则不再重复进入。
        if (!m_degraded)
            enterDegraded(errorString);
    });

    m_camera->start();

    if (m_camera->error() != QCamera::NoError)
    {
        enterDegraded(m_camera->errorString());
        return true;
    }

    m_running = true;
    qDebug() << "[CameraSource] started:" << device.description();
    return true;
}

void CameraSource::stop()
{
    m_running = false;
    releaseCamera();
    if (m_fallback)
        m_fallback->stop();
}

QImage CameraSource::nextFrame()
{
    if (m_degraded && m_fallback)
        return m_fallback->nextFrame();

    QMutexLocker lock(&m_frameMutex);
    return m_latestFrame.copy();
}

monitor::SourceType CameraSource::type() const
{
    return m_degraded ? monitor::SourceType::Virtual : monitor::SourceType::Camera;
}

bool CameraSource::isReady() const
{
    if (m_degraded)
        return m_fallback && m_fallback->isReady();

    QMutexLocker lock(&m_frameMutex);
    return m_running && !m_latestFrame.isNull();
}

QStringList CameraSource::availableCameras()
{
    QStringList names;
    const auto inputs = QMediaDevices::videoInputs();
    for (const QCameraDevice& dev : inputs)
        names << dev.description();
    return names;
}

void CameraSource::onFrameChanged(const QVideoFrame& frame)
{
    const QImage img = convertFrame(frame);
    if (img.isNull())
        return;

    QMutexLocker lock(&m_frameMutex);
    m_latestFrame = img;
}

void CameraSource::enterDegraded(const QString& reason)
{
    releaseCamera();
    m_degraded = true;
    m_fallback = std::make_unique<VirtualSource>(m_deviceId, m_channel, m_fps, nullptr);
    m_fallback->start();
    m_running = true;

    qWarning() << "[CameraSource] degraded to virtual:" << reason;
    emit degradedToVirtual(m_deviceId, m_channel, reason);
}

void CameraSource::releaseCamera()
{
    if (m_camera)
    {
        m_camera->stop();
        delete m_camera;
        m_camera = nullptr;
    }
    delete m_session;
    m_session = nullptr;
    delete m_sink;
    m_sink = nullptr;

    QMutexLocker lock(&m_frameMutex);
    m_latestFrame = QImage();
}

QImage CameraSource::convertFrame(const QVideoFrame& frame)
{
    if (!frame.isValid())
        return {};

    // 首选框架转换；失败再按原始缓冲手工构造（行跨度对齐），统一 copy 脱离帧缓冲深拷贝。
    QImage img = frame.toImage();
    if (!img.isNull())
        return img.copy();

    QVideoFrame f = frame;
    if (f.map(QVideoFrame::ReadOnly))
    {
        const QVideoFrameFormat::PixelFormat pix = f.pixelFormat();
        const QImage::Format fmt = QVideoFrameFormat::imageFormatFromPixelFormat(pix);
        if (fmt != QImage::Format_Invalid)
        {
            img = QImage(reinterpret_cast<const uchar*>(f.bits(0)),
                         f.width(), f.height(),
                         f.bytesPerLine(0), fmt).copy();
        }
        f.unmap();
    }
    return img;
}

} // namespace devsim
