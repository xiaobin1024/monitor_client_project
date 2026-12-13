#ifndef DEVICE_SIMULATOR_CAMERA_SOURCE_H
#define DEVICE_SIMULATOR_CAMERA_SOURCE_H

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <memory>

#include "device_simulator/iframe_source.h"

class QCamera;
class QMediaCaptureSession;
class QVideoSink;
class QVideoFrame;

namespace devsim {

class VirtualSource;


// 摄像头源（设计文档 1.3）：枚举本机摄像头，经 Multimedia 取帧转 QImage；
// 枚举 / 打开失败时内部回退虚拟源，并发出降级信号。
// 继承 QObject 以接入信号槽与后续对象树；IFrameSource 为纯虚接口，二者不构成菱形继承。
class CameraSource : public QObject, public IFrameSource {
    Q_OBJECT
public:
    CameraSource(std::uint32_t deviceId, std::uint8_t channel,
                 std::uint16_t fps, QObject* parent = nullptr);
    ~CameraSource() override;

    bool start() override;
    void stop() override;
    QImage nextFrame() override;
    monitor::SourceType type() const override;
    bool isReady() const override;

    // 枚举本机摄像头名称列表（ description ）
    static QStringList availableCameras();
    // 是否已降级为虚拟源
    bool isDegraded() const { return m_degraded; }

signals:
    void degradedToVirtual(std::uint32_t deviceId, std::uint8_t channel,
                           const QString& reason);

private slots:
    void onFrameChanged(const QVideoFrame& frame);

private:
    void releaseCamera();
    void enterDegraded(const QString& reason);
    static QImage convertFrame(const QVideoFrame& frame);

    std::uint32_t m_deviceId = 0;
    std::uint8_t  m_channel  = 0;
    std::uint16_t m_fps      = 0;

    QCamera*              m_camera  = nullptr;
    QMediaCaptureSession* m_session = nullptr;
    QVideoSink*           m_sink    = nullptr;

    mutable QMutex m_frameMutex;
    QImage         m_latestFrame;
    bool           m_running  = false;
    bool           m_degraded = false;
    std::unique_ptr<VirtualSource> m_fallback;
};

} // namespace devsim

#endif // DEVICE_SIMULATOR_CAMERA_SOURCE_H
