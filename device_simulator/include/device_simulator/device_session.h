#ifndef DEVICE_SIMULATOR_DEVICE_SESSION_H
#define DEVICE_SIMULATOR_DEVICE_SESSION_H

#include <cstdint>
#include <memory>

#include <QObject>
#include <QString>
#include <QTimer>

#include "monitor/MessageTypes.h"
#include "device_simulator/device_manager.h"
#include "device_simulator/iframe_source.h"
#include "device_simulator/reporter.h"

namespace devsim {

// 一路设备的装配配置：平台连接参数 + 设备身份 + 编码参数。
struct SessionConfig {
    QString              host;
    quint16              port = 0;
    monitor::Device     device;
    std::uint16_t        jpegQuality = 75;
};

// 设备装配会话（方案 A）：把帧源工厂、DeviceManager、Reporter、采集定时器与
// JPEG 编码串成一条闭环。main 只构造本类并进入事件循环，不在入口写装配逻辑；
// 测试直接构造本类、接本地回环桩验证闭环。
//
// 生命周期：start() 造帧源、登记设备、连接注册；注册成功（Ok）才启动采集定时器；
// 断连停采；stop() 停定时器、停帧源、断开 Reporter。W3 单线程事件循环，
// 取帧与编码都在主线程，独立采集线程留 W7。
class DeviceSession : public QObject {
    Q_OBJECT
public:
    explicit DeviceSession(const SessionConfig& cfg, QObject* parent = nullptr);
    ~DeviceSession() override;

    // 造帧源、登记本地设备表、连接平台并发起注册。
    void start();
    // 停采集定时器、停帧源、断开 Reporter。
    void stop();

    // 测试 / 调试观察口：是否处于采集上行状态。
    bool isStreaming() const { return m_streaming; }
    const monitor::Device& device() const { return m_cfg.device; }
    IFrameSource* source() const { return m_source.get(); }
    // 暴露 Reporter 引用，便于测试接线信号、关闭自动重连与观察上报。
    Reporter& reporter() { return m_reporter; }

signals:
    // 注册应答成功，采集定时器已启动。
    void online();
    // 平台连接断开，采集已停。
    void offline();
    // 注册应答失败（结果码非 Ok），未启动采集。
    void registerFailed(quint8 resultCode);

private slots:
    void onRegistered(quint32 deviceId, quint8 resultCode);
    void onPlatformDisconnected();
    void onCaptureTimeout();

private:
    void startCaptureTimer();
    void stopCaptureTimer();
    // QImage 编码为 JPEG 字节；失败返回空字节。
    QByteArray encodeJpeg(const QImage& image) const;

    SessionConfig          m_cfg;
    std::unique_ptr<IFrameSource> m_source;
    DeviceManager          m_manager;
    Reporter               m_reporter;
    QTimer*                m_captureTimer = nullptr;
    std::uint32_t          m_frameSeq = 0;
    bool                   m_streaming = false;
};

} // namespace devsim

#endif // DEVICE_SIMULATOR_DEVICE_SESSION_H
