#include "platform/configcenter.h"

#include <QDateTime>
#include <QDebug>

#include "platform/gateway.h"
#include "platform/session.h"
#include "monitor/CommandCode.h"
#include "monitor/PayloadCodec.h"
#include "monitor/ProtocolDefs.h"

namespace platform {

ConfigCenter::ConfigCenter(Gateway* gateway, QObject* parent)
    : QObject(parent), m_gateway(gateway)
{
    m_retryTimer = new QTimer(this);
    connect(m_retryTimer, &QTimer::timeout, this, &ConfigCenter::tickRetry);
    m_retryTimer->start(static_cast<int>(m_retryIntervalMs));
}

quint32 ConfigCenter::applyConfig(Session* clientSession, quint32 clientSeq,
                                  quint32 deviceId, const monitor::Config& config)
{
    PendingConfig entry;
    entry.seq = m_sequence.next();
    entry.deviceId = deviceId;
    entry.config = config;
    entry.clientSession = clientSession;
    entry.clientSeq = clientSeq;
    entry.retries = 0;
    entry.nextRetryTs = QDateTime::currentMSecsSinceEpoch() + m_retryIntervalMs;

    {
        QMutexLocker lock(&m_mutex);
        m_pending.insert(entry.seq, entry);
        m_byDevice[deviceId].push_back(entry.seq);
    }

    if (!sendPush(entry)) {
        {
            QMutexLocker lock(&m_mutex);
            removePending(entry.seq);
        }
        sendConfigAck(entry, static_cast<std::uint8_t>(monitor::ResultCode::NoDevice),
                      "device offline");
        emit configApplied(deviceId, false);
        return monitor::SEQ_INVALID;
    }
    return entry.seq;
}

void ConfigCenter::onAck(quint32 seq, std::uint8_t resultCode)
{
    PendingConfig removed;
    bool found = false;
    {
        QMutexLocker lock(&m_mutex);
        auto it = m_pending.find(seq);
        if (it == m_pending.end()) {
            return;
        }
        removed = it.value();
        removePending(seq);
        found = true;
    }
    if (found) {
        const bool ok = resultCode == static_cast<std::uint8_t>(monitor::ResultCode::Ok);
        sendConfigAck(removed, resultCode, ok ? "ok" : "device rejected");
        emit configApplied(removed.deviceId, ok);
    }
}

void ConfigCenter::setTimeout(qint64 ms)
{
    if (ms <= 0) {
        return;
    }
    m_retryIntervalMs = ms;
    if (m_retryTimer) {
        m_retryTimer->setInterval(static_cast<int>(ms));
    }
}

void ConfigCenter::setMaxRetries(int n)
{
    if (n >= 0) {
        m_maxRetries = n;
    }
}

int ConfigCenter::pendingCount(quint32 deviceId) const
{
    QMutexLocker lock(&m_mutex);
    if (deviceId == 0) {
        return static_cast<int>(m_pending.size());
    }
    auto it = m_byDevice.find(deviceId);
    return it == m_byDevice.end() ? 0 : it->size();
}

bool ConfigCenter::getPending(quint32 seq, monitor::Config& out) const
{
    QMutexLocker lock(&m_mutex);
    auto it = m_pending.find(seq);
    if (it == m_pending.end()) {
        return false;
    }
    out = it->config;
    return true;
}

void ConfigCenter::onConfigApplyReceived(Session* session, quint32 deviceId,
                                         const monitor::Config& config, quint32 clientSeq)
{
    applyConfig(session, clientSeq, deviceId, config);
}

void ConfigCenter::onCommandAckReceived(Session* /*session*/, quint32 seq,
                                         std::uint8_t resultCode)
{
    onAck(seq, resultCode);
}

void ConfigCenter::onDeviceOffline(quint32 deviceId, std::uint8_t /*reason*/)
{
    QVector<PendingConfig> expired;
    {
        QMutexLocker lock(&m_mutex);
        auto it = m_byDevice.find(deviceId);
        if (it == m_byDevice.end()) {
            return;
        }
        for (quint32 seq : it.value()) {
            auto pit = m_pending.find(seq);
            if (pit != m_pending.end()) {
                expired.push_back(pit.value());
            }
        }
        for (quint32 seq : it.value()) {
            m_pending.remove(seq);
        }
        m_byDevice.erase(it);
    }
    for (const auto& entry : expired) {
        sendConfigAck(entry, static_cast<std::uint8_t>(monitor::ResultCode::NoDevice),
                      "device offline");
    }
}

void ConfigCenter::tickRetry()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QVector<PendingConfig> retry;
    QVector<PendingConfig> expired;
    QVector<quint32> expiredSeqs;

    {
        QMutexLocker lock(&m_mutex);
        const auto keys = m_pending.keys();
        for (quint32 seq : keys) {
            auto it = m_pending.find(seq);
            if (it == m_pending.end()) {
                continue;
            }
            if (it->nextRetryTs > now) {
                continue;
            }
            if (it->retries >= m_maxRetries) {
                expired.push_back(it.value());
                expiredSeqs.push_back(seq);
            } else {
                retry.push_back(it.value());
                it->retries++;
                it->nextRetryTs = now + m_retryIntervalMs;
            }
        }
        for (quint32 seq : expiredSeqs) {
            removePending(seq);
        }
    }

    for (const auto& entry : retry) {
        sendPush(entry);
    }
    for (const auto& entry : expired) {
        emit configTimeout(entry.deviceId, entry.config);
        sendConfigAck(entry, static_cast<std::uint8_t>(monitor::ResultCode::BusyTimeout),
                      "retry timeout");
        emit configApplied(entry.deviceId, false);
    }
}

bool ConfigCenter::sendPush(const PendingConfig& entry)
{
    if (!m_gateway) {
        return true; // 单元测试桩：跳过实际下发，保留待配对条目供表操作断言
    }
    const auto payload = monitor::serializeConfig(entry.config);
    return m_gateway->sendToDevice(entry.deviceId, monitor::Cmd::CmdPush, entry.config.channel,
                                  entry.seq, payload);
}

void ConfigCenter::sendConfigAck(const PendingConfig& entry, std::uint8_t resultCode,
                                 const std::string& message)
{
    if (!m_gateway) {
        return; // 单元测试桩：跳过实际下发
    }
    const auto payload = monitor::serializeAck(resultCode, message);
    m_gateway->sendToSession(entry.clientSession, monitor::Cmd::ConfigAck, entry.deviceId,
                             entry.config.channel, entry.clientSeq, payload);
}

void ConfigCenter::removePending(quint32 seq)
{
    auto it = m_pending.find(seq);
    if (it == m_pending.end()) {
        return;
    }
    const quint32 deviceId = it->deviceId;
    m_pending.erase(it);

    auto dit = m_byDevice.find(deviceId);
    if (dit != m_byDevice.end()) {
        dit->removeOne(seq);
        if (dit->isEmpty()) {
            m_byDevice.erase(dit);
        }
    }
}

} // namespace platform
