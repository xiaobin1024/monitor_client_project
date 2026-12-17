#include "platform/registry.h"

#include <QDateTime>
#include <QDebug>

#include "platform/gateway.h"
#include "platform/session.h"
#include "monitor/CommandCode.h"
#include "monitor/PayloadCodec.h"

namespace platform {

DeviceRegistry::DeviceRegistry(Gateway* gateway, QObject* parent)
    : QObject(parent), m_gateway(gateway) {}

void DeviceRegistry::upsert(const monitor::Device& device)
{
    QMutexLocker lock(&m_mutex);
    m_devices.insert(device.deviceId, device);
}

void DeviceRegistry::markOnline(quint32 deviceId, bool online)
{
    QMutexLocker lock(&m_mutex);
    auto it = m_devices.find(deviceId);
    if (it == m_devices.end()) {
        return;
    }
    it->status = online ? monitor::DeviceStatus::Online : monitor::DeviceStatus::Offline;
}

void DeviceRegistry::remove(quint32 deviceId)
{
    QMutexLocker lock(&m_mutex);
    m_devices.remove(deviceId);
}

monitor::Device DeviceRegistry::get(quint32 deviceId) const
{
    QMutexLocker lock(&m_mutex);
    auto it = m_devices.find(deviceId);
    if (it == m_devices.end()) {
        return monitor::Device{};
    }
    return it.value();
}

QVector<monitor::Device> DeviceRegistry::list() const
{
    QMutexLocker lock(&m_mutex);
    QVector<monitor::Device> out;
    out.reserve(static_cast<int>(m_devices.size()));
    for (const auto& d : m_devices) {
        out.push_back(d);
    }
    return out;
}

bool DeviceRegistry::exists(quint32 deviceId) const
{
    QMutexLocker lock(&m_mutex);
    return m_devices.contains(deviceId);
}

void DeviceRegistry::onRegistered(const monitor::Device& device)
{
    monitor::Device d = device;
    d.status = monitor::DeviceStatus::Online;
    d.lastHeartbeat = static_cast<std::uint64_t>(QDateTime::currentMSecsSinceEpoch());
    upsert(d);
}

void DeviceRegistry::onHeartbeat(quint32 deviceId, const monitor::Device& device)
{
    QMutexLocker lock(&m_mutex);
    auto it = m_devices.find(deviceId);
    if (it == m_devices.end()) {
        // 目录中不存在：丢弃并记日志，不补登。
        qWarning("[Registry] 心跳来自未登记设备 %u，丢弃", deviceId);
        return;
    }
    it->fps = device.fps;
    it->status = device.status;
    it->alarmFlag = device.alarmFlag;
    it->lastHeartbeat = device.lastHeartbeat;
}

void DeviceRegistry::onOffline(quint32 deviceId)
{
    remove(deviceId);
}

void DeviceRegistry::onListQuery(Session* session, quint32 seq)
{
    std::vector<monitor::Device> devices;
    {
        QMutexLocker lock(&m_mutex);
        devices.reserve(m_devices.size());
        for (const auto& d : m_devices) {
            devices.push_back(d);
        }
    }

    const auto payload = monitor::serializeDeviceList(devices);
    if (m_gateway) {
        m_gateway->sendToSession(session, monitor::Cmd::DeviceListResp, 0, 0, seq, payload);
    }
}

} // namespace platform
