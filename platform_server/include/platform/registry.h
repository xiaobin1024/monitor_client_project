#ifndef PLATFORM_REGISTRY_H
#define PLATFORM_REGISTRY_H

#include <cstdint>

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QVector>

#include "monitor/MessageTypes.h"

namespace platform {

class Gateway;
class Session;

// 设备目录（设计文档 2.3）：维护平台侧在线设备目录，deviceId 去重、心跳信息刷新，
// 承接 Gateway 注册 / 心跳 / 离线信号落表，并响应客户端目录查询组 DeviceListResp 应答。
// 离线即摘除，不保留置灰条目；心跳到了但目录无该设备则丢弃记日志，不补登。本类不做
// 帧转发、告警流转、录像落盘与配置下发。W4 单线程事件循环，目录表互斥锁保护。
class DeviceRegistry : public QObject {
    Q_OBJECT
public:
    explicit DeviceRegistry(Gateway* gateway, QObject* parent = nullptr);

    // 新增 / 更新设备；同号覆盖旧条目，不产生第二条。
    void upsert(const monitor::Device& device);
    // 标记目录内条目的在线状态；不存在为空操作。
    void markOnline(quint32 deviceId, bool online);
    // 彻底移除设备；不存在为空操作。
    void remove(quint32 deviceId);
    // 查单个；不存在返回标记无效的默认值（deviceId=0）。
    monitor::Device get(quint32 deviceId) const;
    // 全量目录拷贝（供目录应答）。
    QVector<monitor::Device> list() const;
    // 是否存在。
    bool exists(quint32 deviceId) const;

public slots:
    // 设备注册帧到达：入表置在线，记最后心跳。
    void onRegistered(const monitor::Device& device);
    // 心跳到达：刷新帧率 / 心跳时间戳；目录不存在则丢弃记日志，不补登。
    void onHeartbeat(quint32 deviceId, const monitor::Device& device);
    // 离线信号到达：从目录摘除，不保留置灰条目。
    void onOffline(quint32 deviceId);
    // 目录查询到达：取全量目录组 DeviceListResp，回填 seq，经 Gateway 下发到来源会话。
    void onListQuery(Session* session, quint32 seq);

private:
    Gateway*                 m_gateway = nullptr;
    mutable QMutex           m_mutex;
    QHash<quint32, monitor::Device> m_devices;
};

} // namespace platform

#endif // PLATFORM_REGISTRY_H
