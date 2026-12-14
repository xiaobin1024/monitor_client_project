#ifndef DEVICE_SIMULATOR_DEVICE_MANAGER_H
#define DEVICE_SIMULATOR_DEVICE_MANAGER_H

#include <QMutex>
#include <cstdint>
#include <vector>

#include "monitor/MessageTypes.h"

namespace devsim {

// 设备表（设计文档 1.4）：维护多路设备的标识、名称、位置、虚拟 IP、通道、
// 状态、帧率、源类型、最后心跳与告警标志；内部互斥锁保护，供 Reporter 上报
// 与本地状态查询。容器统一用 std::vector 对齐 shared 纯标准库定义。
class DeviceManager {
public:
    DeviceManager() = default;
    ~DeviceManager() = default;

    // 注册 / 更新设备：deviceId 已存在则覆盖更新，不存在则追加。
    void addDevice(const monitor::Device& device);

    // 按 deviceId 移除设备；不存在时为空操作。
    void removeDevice(std::uint32_t deviceId);

    // 更新最后心跳时间戳（ms，UTC）；设备不存在时为空操作。
    void updateHeartbeat(std::uint32_t deviceId, qint64 ts);

    // 置 / 清告警标志；设备不存在时为空操作。
    void setAlarmFlag(std::uint32_t deviceId, bool hasAlarm);

    // 查单个；不存在返回标记无效的默认 Device（deviceId 为 0）。
    monitor::Device device(std::uint32_t deviceId) const;

    // 全量目录（返回拷贝，锁内完成复制）。
    std::vector<monitor::Device> devices() const;

    // 是否存在该设备。
    bool contains(std::uint32_t deviceId) const;

    // 清空设备表。
    void clear();

    // 当前设备数量。
    std::size_t count() const;

private:
    mutable QMutex m_mutex;
    std::vector<monitor::Device> m_devices;

    // 不加锁的内部查找，返回下标；不存在返回 -1。
    int indexOf(std::uint32_t deviceId) const;
};

} // namespace devsim

#endif // DEVICE_SIMULATOR_DEVICE_MANAGER_H
