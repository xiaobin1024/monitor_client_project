#include "platform/alertcenter.h"

#include <QDebug>

#include "platform/gateway.h"
#include "platform/session.h"
#include "monitor/CommandCode.h"
#include "monitor/PayloadCodec.h"

namespace platform {

AlertCenter::AlertCenter(Gateway* gateway, QObject* parent)
    : QObject(parent), m_gateway(gateway) {}

quint32 AlertCenter::addAlert(const monitor::Alert& alert)
{
    monitor::Alert record = alert;
    quint32 alarmId = 0;
    {
        QMutexLocker lock(&m_mutex);
        alarmId = m_nextAlarmId++;
        record.alarmId = alarmId;
        record.status = monitor::AlertStatus::Pending;
        m_alerts.insert(alarmId, record);
        m_byDevice[record.deviceId].push_back(alarmId);
        m_order.push_back(alarmId);
        evictIfNeeded();
    }
    emit alertRaised(record);
    return alarmId;
}

void AlertCenter::confirmAlert(quint32 alarmId)
{
    monitor::Alert updated;
    bool found = false;
    {
        QMutexLocker lock(&m_mutex);
        auto it = m_alerts.find(alarmId);
        if (it == m_alerts.end()) {
            return;
        }
        it->status = monitor::AlertStatus::Acked;
        updated = it.value();
        found = true;
    }
    if (found) {
        emit alertStateChanged(updated);
    }
}

void AlertCenter::clearAlert(quint32 alarmId)
{
    monitor::Alert removed;
    bool found = false;
    {
        QMutexLocker lock(&m_mutex);
        auto it = m_alerts.find(alarmId);
        if (it == m_alerts.end()) {
            return;
        }
        removed = it.value();
        m_alerts.erase(it);
        m_byDevice[removed.deviceId].removeOne(alarmId);
        if (m_byDevice[removed.deviceId].isEmpty()) {
            m_byDevice.remove(removed.deviceId);
        }
        m_order.removeOne(alarmId);
        found = true;
    }
    if (found) {
        emit alertStateChanged(removed);
    }
}

monitor::Alert AlertCenter::get(quint32 alarmId) const
{
    QMutexLocker lock(&m_mutex);
    auto it = m_alerts.find(alarmId);
    if (it == m_alerts.end()) {
        return monitor::Alert{};
    }
    return it.value();
}

QVector<monitor::Alert> AlertCenter::list(quint32 deviceId) const
{
    QMutexLocker lock(&m_mutex);
    QVector<monitor::Alert> out;
    if (deviceId == 0) {
        out.reserve(static_cast<int>(m_alerts.size()));
        for (const auto& a : m_alerts) {
            out.push_back(a);
        }
    } else {
        auto it = m_byDevice.find(deviceId);
        if (it == m_byDevice.end()) {
            return out;
        }
        out.reserve(it->size());
        for (quint32 id : it.value()) {
            auto ai = m_alerts.find(id);
            if (ai != m_alerts.end()) {
                out.push_back(ai.value());
            }
        }
    }
    return out;
}

int AlertCenter::removeByDevice(quint32 deviceId)
{
    QVector<quint32> ids;
    {
        QMutexLocker lock(&m_mutex);
        auto it = m_byDevice.find(deviceId);
        if (it == m_byDevice.end()) {
            return 0;
        }
        ids = it.value();
        for (quint32 id : ids) {
            m_alerts.remove(id);
            m_order.removeOne(id);
        }
        m_byDevice.erase(it);
    }
    return static_cast<int>(ids.size());
}

void AlertCenter::onAlertReported(Session* /*session*/, const monitor::Alert& alert)
{
    const quint32 alarmId = addAlert(alert);
    broadcast(get(alarmId), 0);
}

void AlertCenter::onAlertAckReceived(Session* /*session*/, quint32 alarmId, quint32 seq)
{
    confirmAlert(alarmId);
    const monitor::Alert updated = get(alarmId);
    if (updated.deviceId != 0) {
        broadcast(updated, seq);
    }
}

void AlertCenter::onDeviceOffline(quint32 deviceId, quint8 /*reason*/)
{
    removeByDevice(deviceId);
}

void AlertCenter::broadcast(const monitor::Alert& alert, quint32 seq)
{
    if (!m_gateway) {
        return;
    }
    const auto payload = monitor::serializeAlert(alert);
    const auto sessions = m_gateway->clientSessions();
    for (Session* s : sessions) {
        m_gateway->sendToSession(s, monitor::Cmd::AlertDispatch, alert.deviceId,
                                 alert.channel, seq, payload);
    }
}

void AlertCenter::evictIfNeeded()
{
    while (m_alerts.size() > kMaxAlerts && !m_order.isEmpty()) {
        const quint32 oldest = m_order.takeFirst();
        auto it = m_alerts.find(oldest);
        if (it != m_alerts.end()) {
            qWarning("[AlertCenter] 超界淘汰最旧告警 alarmId=%u deviceId=%u",
                     oldest, it->deviceId);
            m_byDevice[it->deviceId].removeOne(oldest);
            if (m_byDevice[it->deviceId].isEmpty()) {
                m_byDevice.remove(it->deviceId);
            }
            m_alerts.erase(it);
        }
    }
}

} // namespace platform
