#ifndef CLIENT_CLIENTPROTOCOL_H
#define CLIENT_CLIENTPROTOCOL_H

#include <cstdint>
#include <vector>

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QVector>

#include "monitor/CommandCode.h"
#include "monitor/MessageTypes.h"
#include "monitor/Sequence.h"

namespace client {

class ClientSession;

// 协议适配层（设计文档 3.2）：承接 ClientSession::frameReceived，按命令码经
// PayloadCodec 解析下行载荷为结构化信号；上行请求组载荷、经序号器分配 seq 后交
// ClientSession::send；维护请求—应答轻量配对表。不持 UI、不存持久状态镜像。
// MVP 单线程事件循环；配对表不挂超时定时器、不做重发，断线清空并复位序号器。
class ClientProtocol : public QObject {
    Q_OBJECT
public:
    explicit ClientProtocol(ClientSession* session, QObject* parent = nullptr);
    ~ClientProtocol() override;

    // ---- 上行请求（组载荷、分配 seq 后交接入层发出） ----

    // 目录查询：0x0100，无载荷。
    void queryDeviceList();
    // 通道订阅：0x0102，无载荷，deviceId/channel 走帧头。
    void subscribe(quint32 deviceId, quint8 channel);
    // 取消订阅：0x0103，无载荷，deviceId/channel 走帧头。
    void unsubscribe(quint32 deviceId, quint8 channel);
    // 回放请求：0x0110，载荷携带设备 / 通道 / 起止时间。
    void queryPlayback(quint32 deviceId, quint8 channel, qint64 startTs, qint64 endTs);
    // 告警确认：0x0113，载荷携带 alarmId + 确认状态。
    void ackAlert(quint32 alarmId, quint8 status);
    // 配置下发：0x0120，载荷携带 Config 结构。
    void applyConfig(quint32 deviceId, const monitor::Config& config);

    // 待配对条目数（测试 / 观察用）。
    int pendingCount() const { return m_pending.size(); }

signals:
    // 目录应答（0x0101）：整份在线设备目录。
    void deviceListReceived(const QVector<monitor::Device>& devices);
    // 实时帧下发（0x0104）：已解出时间戳 / 帧序号 / JPEG 字节。
    void frameDispatchReceived(quint32 deviceId, quint8 channel, qint64 ts,
                               quint32 frameSeq, const QByteArray& jpeg);
    // 回放分片下发（0x0111）：一条分片，客户端按 recordId 归组、index 排序。
    void playbackSegmentReceived(const monitor::PlaybackSegmentPayload& seg);
    // 告警下发（0x0112）：单条告警。
    void alertReceived(const monitor::Alert& alert);
    // 配置应答（0x0122）：resultCode + 可选消息；seq 回填 0x0120 请求序号。
    void configAckReceived(quint32 deviceId, quint8 channel, quint8 resultCode,
                           const QString& message, quint32 seq);

private slots:
    // 接入层一帧拆包完成；按命令码解析载荷，失败记日志丢弃。
    void onFrameReceived(quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                         const std::vector<std::uint8_t>& payload);
    // 连接断开：复位序号器并清空待配对表。
    void onSessionDisconnected();

private:
    // 待配对请求类型；None 表示无需应答配对（订阅 / 退订 / 告警确认）。
    enum class PendingKind { None, DeviceList, Playback, Config };

    // 分配序号；非 None 类型登记进待配对表。
    quint32 nextSeq(PendingKind kind);

    ClientSession*              m_session = nullptr;
    monitor::Sequence           m_seq;
    QHash<quint32, PendingKind> m_pending;
};

} // namespace client

#endif // CLIENT_CLIENTPROTOCOL_H
