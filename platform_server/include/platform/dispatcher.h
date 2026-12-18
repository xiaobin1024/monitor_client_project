#ifndef PLATFORM_DISPATCHER_H
#define PLATFORM_DISPATCHER_H

#include <cstdint>

#include <QByteArray>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPair>
#include <QVector>

namespace platform {

class Gateway;
class Session;

// 多路通道分发（设计文档 2.4）：维护通道订阅关系，把设备上行的实时帧按
// deviceId + channel 广播给订阅该通道的客户端，支持多客户端看同一通道。
// 本类只做实时帧转发：不做片段落盘 / 索引 / 回放（归 RecordStore），不做订阅
// 合法性校验与订阅 ACK。下行经 Gateway 通用会话接口发出，本类不直接持有 socket。
// W4 单线程事件循环，订阅表互斥锁保护。
class StreamDispatcher : public QObject {
    Q_OBJECT
public:
    explicit StreamDispatcher(Gateway* gateway, QObject* parent = nullptr);

    // 登记通道订阅；同一客户端同通道去重，不叠加。
    void subscribe(Session* client, quint32 deviceId, quint8 channel);
    // 退订单通道；不存在为空操作。
    void unsubscribe(Session* client, quint32 deviceId, quint8 channel);
    // 退订该客户端全部通道（断连清理入口）。
    void unsubscribeAll(Session* client);
    // 向通道订阅者转发一实时帧；无订阅者直接丢弃。
    void dispatchFrame(quint32 deviceId, quint8 channel, qint64 ts,
                       quint32 frameSeq, const QByteArray& jpeg);
    // 某通道当前订阅者列表（测试 / 观察用，返回拷贝）。
    QVector<Session*> subscribers(quint32 deviceId, quint8 channel) const;

public slots:
    // 订阅请求到达。
    void onSubscribe(Session* session, quint32 deviceId, quint8 channel, quint32 seq);
    // 退订到达。
    void onUnsubscribe(Session* session, quint32 deviceId, quint8 channel, quint32 seq);
    // 任意会话关闭：退订其全部通道。
    void onSessionClosed(Session* session);
    // 设备实时帧上报到达。
    void onFrameReported(Session* session, quint32 deviceId, quint8 channel, qint64 ts,
                         quint32 frameSeq, const QByteArray& jpeg);

private:
    using ChannelKey = quint64;

    static ChannelKey makeKey(quint32 deviceId, quint8 channel)
    {
        return (static_cast<ChannelKey>(deviceId) << 8) | channel;
    }

    Gateway* m_gateway = nullptr;
    mutable QMutex m_mutex;
    // 正向索引：通道 → 订阅会话列表。
    QHash<ChannelKey, QVector<Session*>> m_byChannel;
    // 反向索引：会话 → 已订阅通道集合（供断连一次清空）。
    QHash<Session*, QVector<QPair<quint32, quint8>>> m_bySession;
};

} // namespace platform

#endif // PLATFORM_DISPATCHER_H
