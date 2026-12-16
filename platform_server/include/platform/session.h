#ifndef PLATFORM_SESSION_H
#define PLATFORM_SESSION_H

#include <cstdint>
#include <vector>

#include <QAbstractSocket>
#include <QObject>
#include <QString>

#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/ProtocolConfig.h"
#include "monitor/ProtocolDefs.h"

class QTcpSocket;

namespace platform {

// 一条 TCP 连接的包装（设计文档 2.1）：持有 socket 与拆包器，把字节流拆成
// 完整帧后以 frameReceived 信号上交 Gateway；对外提供按契约组帧发送。本类不做
// 业务判断（目录 / 分发 / 告警 / 配置均不在此）。W4 单线程事件循环，socket 挂主线程。
class Session : public QObject {
    Q_OBJECT
public:
    explicit Session(QTcpSocket* socket, QObject* parent = nullptr);
    ~Session() override;

    // 按契约帧结构拼装并写 socket；未连接为空操作。
    void send(monitor::Cmd cmd, quint32 deviceId, quint8 channel, quint32 seq,
              const std::vector<std::uint8_t>& payload);
    // 主动断开；socket 由 Qt 对象树回收。
    void close();

    // 定型角色（Gateway 按首帧命令码判定后调用）。
    void setRole(monitor::SessionRole role);
    monitor::SessionRole role() const { return m_role; }

    // 绑定设备号（设备会话注册到达后登记）。
    void bindDevice(quint32 deviceId);
    quint32 deviceId() const { return m_deviceId; }

    // 平台内自增会话编号，客户端侧会话索引与日志用。
    quint32 sessionId() const { return m_sessionId; }

    QString peerAddress() const;
    quint16 peerPort() const;

    // 收到任一上行帧刷新最后活跃时间。
    void touch();
    qint64 lastActiveTs() const { return m_lastActiveTs; }

    bool isConnected() const;

signals:
    // 一帧拆包完成；session 带回本条连接，便于 Gateway 定位来源。
    void frameReceived(quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                       const std::vector<std::uint8_t>& payload, Session* session);
    // 连接已断开（含异常断开）。
    void closed(Session* session);

private slots:
    void onReadyRead();
    void onDisconnected();
    void onSocketError(QAbstractSocket::SocketError error);

private:
    static quint32 nextSessionId();

    QTcpSocket*               m_socket = nullptr;
    monitor::FrameReassembler m_reassembler;
    monitor::SessionRole       m_role = monitor::SessionRole::Unknown;
    quint32                   m_sessionId = 0;
    quint32                   m_deviceId = monitor::SEQ_INVALID;
    qint64                    m_lastActiveTs = 0;
};

} // namespace platform

#endif // PLATFORM_SESSION_H
