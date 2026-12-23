#include "platform/platform_assembly.h"

#include <QDebug>

#include "platform/session.h"

namespace platform {

PlatformAssembly::PlatformAssembly(const QString& dbPath, const QString& frameDir,
                                   QObject* parent)
    : QObject(parent),
      m_gateway(this),
      m_registry(&m_gateway, this),
      m_dispatcher(&m_gateway, this),
      m_recordStore(&m_gateway, this),
      m_alertCenter(&m_gateway, this),
      m_configCenter(&m_gateway, this),
      m_dbPath(dbPath),
      m_frameDir(frameDir)
{
    wire();
}

PlatformAssembly::~PlatformAssembly()
{
    if (m_started) {
        stop();
    }
}

bool PlatformAssembly::start(const QString& host, quint16 port)
{
    // 录像存储为旁路能力：初始化失败降级继续监听，不阻断接入。
    if (!m_recordStore.init(m_dbPath, m_frameDir)) {
        qWarning("[PlatformAssembly] 录像存储初始化失败，旁路降级继续监听");
    }
    if (!m_gateway.listen(host, port)) {
        qWarning("[PlatformAssembly] Gateway 监听 %s:%u 失败", qPrintable(host), port);
        return false;
    }
    m_started = true;
    return true;
}

void PlatformAssembly::stop()
{
    m_gateway.stop();
    m_recordStore.close();
    m_started = false;
}

void PlatformAssembly::wire()
{
    // ---- 设备目录 Registry：注册 / 心跳 / 离线 / 目录查询 ----
    // 槽参数比信号少（丢弃 Session* / channel），用 lambda 显式裁剪后转参。
    connect(&m_gateway, &Gateway::deviceRegistered, this,
            [this](Session*, const monitor::Device& device) { m_registry.onRegistered(device); });
    connect(&m_gateway, &Gateway::deviceHeartbeat, this,
            [this](Session*, quint32 deviceId, const monitor::Device& device) {
                m_registry.onHeartbeat(deviceId, device);
            });
    connect(&m_gateway, &Gateway::deviceOffline, this,
            [this](quint32 deviceId, quint8) { m_registry.onOffline(deviceId); });
    connect(&m_gateway, &Gateway::deviceListQueryReceived, this,
            [this](Session* session, quint32 seq) { m_registry.onListQuery(session, seq); });

    // ---- 多路分发 Dispatcher：订阅 / 退订 / 断连清理 / 实时帧转发 ----
    connect(&m_gateway, &Gateway::subscribeRequested,
            &m_dispatcher, &StreamDispatcher::onSubscribe);
    connect(&m_gateway, &Gateway::unsubscribeRequested,
            &m_dispatcher, &StreamDispatcher::onUnsubscribe);
    connect(&m_gateway, &Gateway::sessionClosed,
            &m_dispatcher, &StreamDispatcher::onSessionClosed);
    connect(&m_gateway, &Gateway::deviceFrameReported,
            &m_dispatcher, &StreamDispatcher::onFrameReported);

    // ---- 录像存储 RecordStore：片段索引 / 回放查询 / 实时帧旁路 ----
    connect(&m_gateway, &Gateway::deviceSegmentReported,
            &m_recordStore, &RecordStore::onSegmentReported);
    connect(&m_gateway, &Gateway::playbackQueryReceived,
            &m_recordStore, &RecordStore::onPlaybackQueryReceived);
    connect(&m_gateway, &Gateway::deviceFrameReported,
            &m_recordStore, &RecordStore::onFrameReported);
    connect(&m_gateway, &Gateway::deviceOffline,
            &m_recordStore, &RecordStore::onDeviceOffline);

    // ---- 告警汇聚 AlertCenter：告警上报 / 告警确认 / 离线清空 ----
    connect(&m_gateway, &Gateway::alertReported,
            &m_alertCenter, &AlertCenter::onAlertReported);
    connect(&m_gateway, &Gateway::alertAckReceived,
            &m_alertCenter, &AlertCenter::onAlertAckReceived);
    connect(&m_gateway, &Gateway::deviceOffline,
            &m_alertCenter, &AlertCenter::onDeviceOffline);

    // ---- 配置下发 ConfigCenter：配置申请 / 指令 ACK / 离线摘除 ----
    connect(&m_gateway, &Gateway::configApplyReceived,
            &m_configCenter, &ConfigCenter::onConfigApplyReceived);
    connect(&m_gateway, &Gateway::commandAckReceived,
            &m_configCenter, &ConfigCenter::onCommandAckReceived);
    connect(&m_gateway, &Gateway::deviceOffline,
            &m_configCenter, &ConfigCenter::onDeviceOffline);
}

} // namespace platform
