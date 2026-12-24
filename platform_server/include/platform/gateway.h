#ifndef PLATFORM_GATEWAY_H
#define PLATFORM_GATEWAY_H

#include <cstdint>
#include <vector>

#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVector>
#include <QTcpServer>

#include "monitor/CommandCode.h"
#include "monitor/MessageTypes.h"
#include "monitor/ProtocolConfig.h"
#include "monitor/ProtocolDefs.h"

namespace platform {

class Session;

// 接入网关（设计文档 2.2）：QTcpServer 监听接入，为每条连接包装一个 Session；
// 维护设备会话表（deviceId → Session*）与客户端会话列表；周期扫描设备会话心跳超时；
// 按角色 + 命令码把完整帧解析后分发为上层信号。本批不做目录落表 / 帧分发 / 告警流转 /
// 配置下发，均由后续模块接信号实现。W4 单线程事件循环，socket 与扫描定时器挂主线程。
class Gateway : public QObject {
    Q_OBJECT
public:
    explicit Gateway(QObject* parent = nullptr);
    ~Gateway() override;

    // 开始监听；成功返回 true。
    bool listen(const QString& host, quint16 port);
    // 停止监听并关闭全部会话。
    void stop();
    // 当前监听端口（测试 / 观察用）。
    quint16 serverPort() const { return m_server ? m_server->serverPort() : 0; }

    // 按设备号查设备会话；无则返回 nullptr。
    Session* deviceSession(quint32 deviceId) const;
    // 全部客户端会话。
    QVector<Session*> clientSessions() const { return m_clients; }
    // 现有会话总数（调试 / 测试观察）。
    int sessionCount() const { return static_cast<int>(m_devices.size() + m_clients.size()); }

    // 按设备号定位会话发送；设备未在线返回 false，内部复用 `sendToSession`。
    bool sendToDevice(quint32 deviceId, monitor::Cmd cmd, quint8 channel, quint32 seq,
                      const std::vector<std::uint8_t>& payload);
    // 按会话指针定位下发；会话为空 / 未连接返回 false；供 Registry 目录应答、Dispatcher 转发、ConfigCenter 下行到任意会话。
    bool sendToSession(Session* session, monitor::Cmd cmd, quint32 deviceId, quint8 channel, quint32 seq,
                       const std::vector<std::uint8_t>& payload);

signals:
    // ---- 设备侧 ----
    // 设备注册帧到达。
    void deviceRegistered(Session* session, const monitor::Device& device);
    // 心跳到达。
    void deviceHeartbeat(Session* session, quint32 deviceId, const monitor::Device& device);
    // 帧上报到达（已解出时间戳 / 帧序号 / JPEG 字节）。
    void deviceFrameReported(Session* session, quint32 deviceId, quint8 channel, qint64 ts,
                             quint32 frameSeq, const QByteArray& jpegBytes);
    // 片段索引到达（W5 RecordStore 接）。
    void deviceSegmentReported(Session* session, const monitor::Record& record);
    // 告警到达。
    void alertReported(Session* session, const monitor::Alert& alert);
    // 心跳超时 / 异常断开判离线。reason：1 心跳超时，2 异常断开。
    void deviceOffline(quint32 deviceId, quint8 reason);

    // ---- 客户端侧 ----
    // 客户端接入（角色定型为 Client）。
    void clientConnected(Session* session);
    // 客户端断开。
    void clientDisconnected(Session* session);
    // 目录查询到达。
    void deviceListQueryReceived(Session* session, quint32 seq);
    // 订阅请求到达。
    void subscribeRequested(Session* session, quint32 deviceId, quint8 channel, quint32 seq);
    // 退订到达。
    void unsubscribeRequested(Session* session, quint32 deviceId, quint8 channel, quint32 seq);
    // 回放请求到达（已解析设备 / 通道 / 起止时间）。
    void playbackQueryReceived(Session* session, quint32 deviceId, quint8 channel, qint64 startTs,
                              qint64 endTs, quint32 seq);
    // 告警确认到达。
    void alertAckReceived(Session* session, quint32 alarmId, quint32 seq);
    // 配置下发请求到达（clientSeq 为客户端请求帧序号，回 ConfigAck 时回填）。
    void configApplyReceived(Session* session, quint32 deviceId, const monitor::Config& config,
                              quint32 clientSeq);
    // 指令 ACK 到达（ConfigCenter 配对出队）。
    void commandAckReceived(Session* session, quint32 seq, std::uint8_t resultCode);

    // ---- 通用 ----
    // 任意会话关闭（设备 / 客户端统一清理入口）。
    void sessionClosed(Session* session);

private slots:
    void onNewConnection();
    void onSessionFrame(quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                        const std::vector<std::uint8_t>& payload, Session* session);
    void onSessionClosed(Session* session);

private:
    // 按首帧命令码定型角色；未识别返回 Unknown。
    static monitor::SessionRole classifyRole(monitor::Cmd cmd);
    // 从两张索引中移除指定会话；返回其原角色。
    monitor::SessionRole removeSession(Session* session);
    // 心跳超时扫描：仅设备会话参与判定。
    void scanHeartbeatTimeout();

    QTcpServer*            m_server = nullptr;
    QTimer*                 m_scanTimer = nullptr;
    QHash<quint32, Session*> m_devices;
    QVector<Session*>      m_clients;
};

} // namespace platform

#endif // PLATFORM_GATEWAY_H
