#include "device_simulator/device_manager.h"

#include <QtGlobal>
#include <algorithm>

namespace devsim {

int DeviceManager::indexOf(std::uint32_t deviceId) const
{
    for (std::size_t i = 0; i < m_devices.size(); ++i) {
        if (m_devices[i].deviceId == deviceId) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void DeviceManager::addDevice(const monitor::Device& device)
{
    QMutexLocker lock(&m_mutex);
    const int idx = indexOf(device.deviceId);
    if (idx >= 0) {
        m_devices[static_cast<std::size_t>(idx)] = device;
    } else {
        m_devices.push_back(device);
    }
}

void DeviceManager::removeDevice(std::uint32_t deviceId)
{
    QMutexLocker lock(&m_mutex);
    const int idx = indexOf(deviceId);
    if (idx >= 0) {
        m_devices.erase(m_devices.begin() + static_cast<std::ptrdiff_t>(idx));
    }
}

void DeviceManager::updateHeartbeat(std::uint32_t deviceId, qint64 ts)
{
    QMutexLocker lock(&m_mutex);
    const int idx = indexOf(deviceId);
    if (idx >= 0) {
        m_devices[static_cast<std::size_t>(idx)].lastHeartbeat =
            static_cast<std::uint64_t>(ts);
    }
}

void DeviceManager::setAlarmFlag(std::uint32_t deviceId, bool hasAlarm)
{
    QMutexLocker lock(&m_mutex);
    const int idx = indexOf(deviceId);
    if (idx >= 0) {
        m_devices[static_cast<std::size_t>(idx)].alarmFlag = hasAlarm ? 1u : 0u;
    }
}

monitor::Device DeviceManager::device(std::uint32_t deviceId) const
{
    QMutexLocker lock(&m_mutex);
    const int idx = indexOf(deviceId);
    if (idx >= 0) {
        return m_devices[static_cast<std::size_t>(idx)];
    }
    return monitor::Device{}; // 无效默认值（deviceId 为 0）
}

std::vector<monitor::Device> DeviceManager::devices() const
{
    QMutexLocker lock(&m_mutex);
    return m_devices;
}

bool DeviceManager::contains(std::uint32_t deviceId) const
{
    QMutexLocker lock(&m_mutex);
    return indexOf(deviceId) >= 0;
}

void DeviceManager::clear()
{
    QMutexLocker lock(&m_mutex);
    m_devices.clear();
}

std::size_t DeviceManager::count() const
{
    QMutexLocker lock(&m_mutex);
    return m_devices.size();
}

} // namespace devsim
