#ifndef DEVICE_SIMULATOR_REPORTER_H
#define DEVICE_SIMULATOR_REPORTER_H

#include <QAbstractSocket>
#include <QByteArray>
#include <QObject>
#include <QString>
#include <cstdint>
#include <vector>

#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/MessageTypes.h"
#include "monitor/ProtocolConfig.h"
#include "monitor/Sequence.h"

class QTcpSocket;
class QTimer;

namespace devsim {

// 平台收发枢纽（设计文档 1.5）：维护 TCP 连接与断线重连，完成注册、心跳、
// 帧 / 片段 / 告警上行，接收配置 / 指令并回 ACK。W3 单线程事件循环，socket
// 挂主线程，信号槽驱动收包；帧编码不在本类完成，只收发字节。
class Reporter : public QObject {
    Q_OBJECT
public:
    explicit Reporter(QObject* parent = nullptr);
    ~Reporter() override;

    // 异步发起连接；缓存 host/port，断线重连复用。
    void connectTo(const QString& host, quint16 port);
    // 主动断开，停定时器与重连。
    void disconnectFrom();

    // 发注册帧并等待注册应答；同时缓存设备，断线重连后自动重新注册。
    void registerDevice(const monitor::Device& device);
    // 发一次心跳；正常由内部心跳定时器触发，公开方法仅供调试 / 手动补发。
    void sendHeartbeat();

    // 步骤 4 上行上报（本轮先留接口位，骨架阶段不组业务帧）。
    void sendFrame(quint32 deviceId, quint8 channel, const QByteArray& jpegBytes,
                   qint64 ts, quint32 seq);
    void sendSegment(quint32 deviceId, quint8 channel, const monitor::Record& record);
    void sendAlert(const monitor::Alert& alert);

    // 步骤 5 下行应答：对平台指令回 ACK，seq 回填原指令序号。
    void ackCommand(quint32 seq, quint8 resultCode, const QString& message = QString());

    void setAutoReconnect(bool enabled);

signals:
    void registered(quint32 deviceId, quint8 resultCode);
    void platformConnected();
    void platformDisconnected();
    void configReceived(const monitor::Config& config);
    void commandReceived(quint32 seq, quint8 cmdType, const monitor::Config& config);
    void alertSent(quint32 alarmId, bool ok);

private slots:
    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void onSocketError(QAbstractSocket::SocketError error);
    void onHeartbeatTimeout();
    void onReconnectTimeout();

private:
    enum class State { Idle, Connecting, Connected, Registered };

    // 待确认告警：已发出等平台 ACK / 断连期间缓存待补发。seq 用于与平台 ACK 配对。
    struct PendingAlert {
        quint32            seq = monitor::SEQ_INVALID;
        monitor::Alert     alert;
    };

    void enterState(State s);
    // 按契约帧结构拼装并写入 socket；未连接时为空操作。
    void sendRaw(monitor::Cmd cmd, quint32 deviceId, quint8 channel,
                 quint32 seq, const std::vector<std::uint8_t>& payload);
    void handleFrame(const monitor::DecodedFrame& frame);
    void handleRegisterAck(const monitor::DecodedFrame& frame);
    void handleCmdPush(const monitor::DecodedFrame& frame);
    void handleAlertAck(const monitor::DecodedFrame& frame);
    // 入队一条告警（有界，超出丢最旧）；Registered 态由 sendAlert 立即发出并入队。
    void enqueueAlert(const monitor::Alert& alert, quint32 seq);
    // 重连重注册成功后，补发队列中尚未确认的告警（重新分配序号）。
    void flushPendingAlerts();
    void startHeartbeat();
    void stopHeartbeat();

    QTcpSocket* m_socket = nullptr;
    QTimer*     m_heartbeatTimer = nullptr;
    QTimer*     m_reconnectTimer = nullptr;

    monitor::Sequence         m_sequence;
    monitor::FrameReassembler m_reassembler;

    State          m_state = State::Idle;
    QString        m_host;
    quint16        m_port = 0;
    bool           m_autoReconnect = true;

    monitor::Device m_registeredDevice;
    quint32        m_pendingRegisterSeq = monitor::SEQ_INVALID;
    quint32        m_deviceId = 0;
    bool           m_registered = false;

    std::vector<PendingAlert> m_pendingAlerts; // 待确认 / 待补发告警队列（有界）
};

} // namespace devsim

#endif // DEVICE_SIMULATOR_REPORTER_H
