#include "platform/dispatcher.h"

#include <algorithm>

#include <QMutexLocker>

#include "platform/gateway.h"
#include "platform/session.h"
#include "monitor/CommandCode.h"
#include "monitor/PayloadCodec.h"

namespace platform {

StreamDispatcher::StreamDispatcher(Gateway* gateway, QObject* parent)
    : QObject(parent), m_gateway(gateway) {}

void StreamDispatcher::subscribe(Session* client, quint32 deviceId, quint8 channel)
{
    if (!client) {
        return;
    }
    const ChannelKey key = makeKey(deviceId, channel);
    QMutexLocker lock(&m_mutex);

    auto& list = m_byChannel[key];
    if (std::find(list.begin(), list.end(), client) != list.end()) {
        return; // 同一客户端同通道已订阅，去重不叠加
    }
    list.push_back(client);

    auto& subs = m_bySession[client];
    if (std::none_of(subs.begin(), subs.end(),
                     [&](const QPair<quint32, quint8>& p) {
                         return p.first == deviceId && p.second == channel;
                     })) {
        subs.push_back({deviceId, channel});
    }
}

void StreamDispatcher::unsubscribe(Session* client, quint32 deviceId, quint8 channel)
{
    if (!client) {
        return;
    }
    const ChannelKey key = makeKey(deviceId, channel);
    QMutexLocker lock(&m_mutex);

    auto it = m_byChannel.find(key);
    if (it != m_byChannel.end()) {
        auto& list = it.value();
        list.erase(std::remove(list.begin(), list.end(), client), list.end());
        if (list.isEmpty()) {
            m_byChannel.erase(it);
        }
    }

    auto sit = m_bySession.find(client);
    if (sit != m_bySession.end()) {
        auto& subs = sit.value();
        subs.erase(std::remove_if(subs.begin(), subs.end(),
                                  [&](const QPair<quint32, quint8>& p) {
                                      return p.first == deviceId && p.second == channel;
                                  }),
                   subs.end());
        if (subs.isEmpty()) {
            m_bySession.erase(sit);
        }
    }
}

void StreamDispatcher::unsubscribeAll(Session* client)
{
    if (!client) {
        return;
    }
    QVector<QPair<quint32, quint8>> channels;
    {
        QMutexLocker lock(&m_mutex);
        auto sit = m_bySession.find(client);
        if (sit == m_bySession.end()) {
            return;
        }
        channels = sit.value();
        m_bySession.erase(sit);
    }

    for (const auto& p : channels) {
        unsubscribe(client, p.first, p.second);
    }
}

void StreamDispatcher::dispatchFrame(quint32 deviceId, quint8 channel, qint64 ts,
                                     quint32 frameSeq, const QByteArray& jpeg)
{
    QVector<Session*> subs;
    {
        QMutexLocker lock(&m_mutex);
        auto it = m_byChannel.find(makeKey(deviceId, channel));
        if (it != m_byChannel.end()) {
            subs = it.value();
        }
    }
    if (subs.isEmpty()) {
        return; // 无订阅者，直接丢弃，不缓存历史
    }

    const auto payload = monitor::serializeFramePayload(
        static_cast<std::uint64_t>(ts), frameSeq,
        reinterpret_cast<const std::uint8_t*>(jpeg.constData()),
        static_cast<std::size_t>(jpeg.size()));

    for (Session* s : subs) {
        if (m_gateway) {
            m_gateway->sendToSession(s, monitor::Cmd::FrameDispatch, deviceId, channel,
                                     frameSeq, payload);
        }
    }
}

QVector<Session*> StreamDispatcher::subscribers(quint32 deviceId, quint8 channel) const
{
    QMutexLocker lock(&m_mutex);
    auto it = m_byChannel.find(makeKey(deviceId, channel));
    return it == m_byChannel.end() ? QVector<Session*>{} : it.value();
}

void StreamDispatcher::onSubscribe(Session* session, quint32 deviceId, quint8 channel,
                                   quint32 /*seq*/)
{
    subscribe(session, deviceId, channel);
}

void StreamDispatcher::onUnsubscribe(Session* session, quint32 deviceId, quint8 channel,
                                     quint32 /*seq*/)
{
    unsubscribe(session, deviceId, channel);
}

void StreamDispatcher::onSessionClosed(Session* session)
{
    unsubscribeAll(session);
}

void StreamDispatcher::onFrameReported(Session* /*session*/, quint32 deviceId, quint8 channel,
                                      qint64 ts, quint32 frameSeq, const QByteArray& jpeg)
{
    dispatchFrame(deviceId, channel, ts, frameSeq, jpeg);
}

} // namespace platform
