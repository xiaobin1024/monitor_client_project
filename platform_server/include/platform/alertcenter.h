#ifndef PLATFORM_ALERTCENTER_H
#define PLATFORM_ALERTCENTER_H

#include <cstdint>

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QVector>

#include "monitor/MessageTypes.h"

namespace platform {

class Gateway;
class Session;

// 告警中心（设计文档 2.6）：汇聚设备上报的告警，在内存有界表中做
// Pending → Acked 状态流转；新告警与状态变更经 Gateway 广播在线客户端；
// 设备离线时按设备清空其遗留告警。与 DeviceRegistry、StreamDispatcher、RecordStore
// 平级，均为 Gateway 下游消费者，模块间无直接调用；本类不直接持有 socket。
// 表结构：主索引 alarmId → Alert，设备反查 deviceId → alarmIds，外加插入顺序表供超界淘汰。
// W4 单线程事件循环，表访问互斥锁保护。
class AlertCenter : public QObject {
    Q_OBJECT
public:
    // 内存表容量上限；超界按入表顺序淘汰最旧。
    static constexpr int kMaxAlerts = 500;

    explicit AlertCenter(Gateway* gateway, QObject* parent = nullptr);

    // 入库；平台分配自增 alarmId 并返回；入参自带的 alarmId 被忽略，状态置 Pending。
    quint32 addAlert(const monitor::Alert& alert);
    // 待确认 → 已确认；不存在为空操作。
    void confirmAlert(quint32 alarmId);
    // 直接从内存表移除该记录；不引入 Cleared 枚举；不存在为空操作。
    void clearAlert(quint32 alarmId);
    // 查单条；不存在返回 deviceId=0 的默认无效值。
    monitor::Alert get(quint32 alarmId) const;
    // deviceId=0 返回全量；否则按设备过滤。
    QVector<monitor::Alert> list(quint32 deviceId = 0) const;
    // 离线清理入口：删除该设备全部告警，返回移除条数（测试 / 观察用）。
    int removeByDevice(quint32 deviceId);

public slots:
    // 设备告警上报到达：入库并广播在线客户端。
    void onAlertReported(Session* session, const monitor::Alert& alert);
    // 客户端告警确认到达：状态流转并广播变更。
    void onAlertAckReceived(Session* session, quint32 alarmId, quint32 seq);
    // 设备离线：按设备清空其全部告警，其他设备保留。
    void onDeviceOffline(quint32 deviceId, quint8 reason);

signals:
    // 新告警入表通知（观察信号，供测试与装配层扩展）。
    void alertRaised(const monitor::Alert& alert);
    // 状态流转 / 清除后的告警变更通知（观察信号）。
    void alertStateChanged(const monitor::Alert& alert);

private:
    // 遍历在线客户端会话下发 AlertDispatch；gateway 为空时跳过实际下发；seq 回填请求帧头。
    void broadcast(const monitor::Alert& alert, quint32 seq);
    // 超界淘汰最旧告警（调用方已持锁）。
    void evictIfNeeded();

    Gateway*                 m_gateway = nullptr;
    mutable QMutex           m_mutex;
    QHash<quint32, monitor::Alert> m_alerts;
    QHash<quint32, QVector<quint32>> m_byDevice;
    QVector<quint32>         m_order; // 插入顺序，供淘汰最旧
    quint32                  m_nextAlarmId = 1;
};

} // namespace platform

#endif // PLATFORM_ALERTCENTER_H
