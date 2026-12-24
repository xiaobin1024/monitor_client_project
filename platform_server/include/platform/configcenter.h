#ifndef PLATFORM_CONFIGCENTER_H
#define PLATFORM_CONFIGCENTER_H

#include <cstdint>

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QTimer>
#include <QVector>

#include "monitor/MessageTypes.h"
#include "monitor/ProtocolConfig.h"
#include "monitor/Sequence.h"

namespace platform {

class Gateway;
class Session;

// 配置下发中心（设计文档 2.7）：承接客户端配置申请，向采集端下发
// CmdPush(0x0121)，按 seq 维护"请求—应答"配对表；设备 CmdAck(0x0020) 回写配对结果，
// 超时未 ACK 按上限重发，到上限判定失败。与 DeviceRegistry、StreamDispatcher、
// RecordStore、AlertCenter 平级，均为 Gateway 下游消费者，模块间无直接调用；本类不直接持有
// socket，下发一律经 Gateway。
// 表结构：主索引 seq → PendingConfig，设备反查 deviceId → seqList；重发由单 QTimer 周期扫描。
// W4 单线程事件循环，表访问互斥锁保护。
class ConfigCenter : public QObject {
    Q_OBJECT
public:
    explicit ConfigCenter(Gateway* gateway, QObject* parent = nullptr);

    // 下发入口：登记配对并向设备下发 CmdPush；返回平台分配的 seq；设备不在线 / 下发失败
    // 不进重发队列，返回 SEQ_INVALID。clientSession / clientSeq 用于最终回 ConfigAck 给发起客户端。
    quint32 applyConfig(Session* clientSession, quint32 clientSeq, quint32 deviceId,
                         const monitor::Config& config);
    // 设备 ACK 回写配对表；不存在的 seq 为空操作。
    void onAck(quint32 seq, std::uint8_t resultCode);
    // 设置重发间隔 / 最大重发次数（默认取 ProtocolConfig 常量）。
    void setTimeout(qint64 ms);
    void setMaxRetries(int n);
    // 待配对条目数；deviceId=0 返回全量，测试 / 观察用。
    int pendingCount(quint32 deviceId = 0) const;
    // 查单条待配对配置；不存在返回 false（测试 / 观察用）。
    bool getPending(quint32 seq, monitor::Config& out) const;

public slots:
    // 客户端配置申请到达：登记并下发到采集端；clientSeq 为客户端请求帧序号，回 ACK 时回填。
    void onConfigApplyReceived(Session* session, quint32 deviceId, const monitor::Config& config,
                                quint32 clientSeq);
    // 设备指令 ACK 到达：按 seq 配对出队。
    void onCommandAckReceived(Session* session, quint32 seq, std::uint8_t resultCode);
    // 设备离线：摘除其全部待配对条目，不补发离线期间配置。
    void onDeviceOffline(quint32 deviceId, std::uint8_t reason);
    // 周期扫描配对表：到超时点重发或超限判定；QTimer 槽，测试可直调推进。
    void tickRetry();

signals:
    // 配置下发最终结果：ACK 成功 / 下发失败 / 重发超限失败。
    void configApplied(quint32 deviceId, bool ok);
    // 重发达到上限仍未收到 ACK（观察信号）。
    void configTimeout(quint32 deviceId, const monitor::Config& config);

private:
    struct PendingConfig {
        quint32            seq = 0;
        quint32            deviceId = 0;
        monitor::Config    config;
        Session*           clientSession = nullptr; // 发起配置申请的客户端会话
        quint32            clientSeq = 0;           // 客户端请求序号，回 ConfigAck 回填
        int                retries = 0;       // 已重发次数
        qint64             nextRetryTs = 0;    // 下次超时时间（ms，UTC）
    };

    // 下发一条 CmdPush；gateway 为空（单元测试桩）时跳过实际下发视为已投递；
    // 设备不在线 / 发送失败返回 false。
    bool sendPush(const PendingConfig& entry);
    // 向发起客户端回 ConfigAck(0x0122)；gateway 为空（桩）或会话已断开则静默丢弃。
    void sendConfigAck(const PendingConfig& entry, std::uint8_t resultCode,
                       const std::string& message);
    // 出队并同步清理两索引（调用方已持锁）。
    void removePending(quint32 seq);

    Gateway*                         m_gateway = nullptr;
    mutable QMutex                  m_mutex;
    QHash<quint32, PendingConfig>  m_pending;
    QHash<quint32, QVector<quint32>> m_byDevice;
    monitor::Sequence                m_sequence;
    QTimer*                         m_retryTimer = nullptr;
    qint64                          m_retryIntervalMs = monitor::CMD_RETRY_INTERVAL_MS;
    int                             m_maxRetries = monitor::CMD_RETRY_MAX;
};

} // namespace platform

#endif // PLATFORM_CONFIGCENTER_H
