#ifndef CLIENT_CLIENTSESSION_H
#define CLIENT_CLIENTSESSION_H

#include <cstdint>
#include <vector>

#include <QAbstractSocket>
#include <QObject>
#include <QString>

#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"

class QTcpSocket;

namespace client {

// 网络接入层（设计文档 3.1）：主动连接平台，内部自建 socket 并持有拆包器，
// 把字节流拆成完整帧后以 frameReceived 信号上交协议层；对外提供按契约组帧发送。
// 本类不做业务判断（目录 / 订阅 / 回放 / 告警 / 配置解析均不在此）。
// 与平台 platform::Session 的差异：Session 被动接管 accept 连接、定型角色 / 绑定设备 /
// 记最后活跃时间；本类主动出站连接，本身即 Client，不做角色判定与心跳超时扫描。
// MVP 单线程事件循环，socket 挂主线程；客户端为单连接，接入层信号不带来源会话指针。
class ClientSession : public QObject {
    Q_OBJECT
public:
    explicit ClientSession(QObject* parent = nullptr);
    ~ClientSession() override;

    // 异步发起连接；重复调用先断开旧连接再重连。
    void connectTo(const QString& host, quint16 port);
    // 主动断开；socket 由 Qt 对象树回收。
    void disconnectFrom();

    bool isConnected() const;
    QString peerAddress() const;
    quint16 peerPort() const;

    // 按契约帧结构拼装并写 socket；未连接为空操作。
    void send(monitor::Cmd cmd, quint32 deviceId, quint8 channel, quint32 seq,
              const std::vector<std::uint8_t>& payload);

signals:
    // TCP 建立。
    void connected();
    // 断开（含异常断开）。
    void disconnected();
    // 一帧拆包完成；载荷为原始字节，解析交给 ClientProtocol。
    void frameReceived(quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                       const std::vector<std::uint8_t>& payload);

private slots:
    void onConnected();
    void onReadyRead();
    void onDisconnected();
    void onSocketError(QAbstractSocket::SocketError error);

private:
    QTcpSocket*               m_socket = nullptr;
    monitor::FrameReassembler m_reassembler;
};

} // namespace client

#endif // CLIENT_CLIENTSESSION_H
