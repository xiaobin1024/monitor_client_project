#include "platform/gateway.h"

#include <QDateTime>
#include <QDebug>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include "platform/session.h"
#include "monitor/Codec.h"
#include "monitor/PayloadCodec.h"

namespace platform {

Gateway::Gateway(QObject* parent)
    : QObject(parent)
{
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &Gateway::onNewConnection);

    m_scanTimer = new QTimer(this);
    connect(m_scanTimer, &QTimer::timeout, this, &Gateway::scanHeartbeatTimeout);
    m_scanTimer->start(monitor::HEARTBEAT_INTERVAL_MS);
}

Gateway::~Gateway() = default;

bool Gateway::listen(const QString& host, quint16 port)
{
    return m_server->listen(QHostAddress(host), port);
}

void Gateway::stop()
{
    m_scanTimer->stop();
    m_server->close();

    for (Session* s : m_devices) {
        s->close();
    }
    for (Session* s : m_clients) {
        s->close();
    }
    m_devices.clear();
    m_clients.clear();
}

Session* Gateway::deviceSession(quint32 deviceId) const
{
    const auto it = m_devices.find(deviceId);
    return it == m_devices.end() ? nullptr : it.value();
}

bool Gateway::sendToDevice(quint32 deviceId, monitor::Cmd cmd, quint8 channel, quint32 seq,
                           const std::vector<std::uint8_t>& payload)
{
    return sendToSession(deviceSession(deviceId), cmd, deviceId, channel, seq, payload);
}

bool Gateway::sendToSession(Session* session, monitor::Cmd cmd, quint32 deviceId, quint8 channel, quint32 seq,
                            const std::vector<std::uint8_t>& payload)
{
    if (!session || !session->isConnected()) {
        return false;
    }
    session->send(cmd, deviceId, channel, seq, payload);
    return true;
}

void Gateway::onNewConnection()
{
    while (m_server->hasPendingConnections()) {
        QTcpSocket* socket = m_server->nextPendingConnection();
        auto* session = new Session(socket, this);

        connect(session, &Session::frameReceived, this, &Gateway::onSessionFrame);
        connect(session, &Session::closed, this, &Gateway::onSessionClosed);
    }
}

void Gateway::onSessionFrame(quint16 cmdRaw, quint32 deviceId, quint8 channel, quint32 seq,
                             const std::vector<std::uint8_t>& payload, Session* session)
{
    const auto cmd = static_cast<monitor::Cmd>(cmdRaw);

    // 首帧定型；已定型的会话沿用既有角色。
    if (session->role() == monitor::SessionRole::Unknown) {
        const auto role = classifyRole(cmd);
        session->setRole(role);
        if (role == monitor::SessionRole::Unknown) {
            qWarning("[Gateway] 未识别命令码 0x%04X，会话保持 Unknown 不强行定型", cmdRaw);
            return;
        }
    }

    // 定型后统一进入对应索引；注册帧随后按载荷设备号修正 key。
    if (session->role() == monitor::SessionRole::Device) {
        if (!m_devices.contains(deviceId)) {
            m_devices.insert(deviceId, session);
        }
    } else if (session->role() == monitor::SessionRole::Client) {
        if (!m_clients.contains(session)) {
            m_clients.push_back(session);
            emit clientConnected(session);
        }
    }

    monitor::Reader reader(payload.data(), payload.size());

    if (session->role() == monitor::SessionRole::Device) {
        switch (cmd) {
        case monitor::Cmd::DeviceRegister: {
            monitor::Device device;
            if (!monitor::parseDevice(reader, device)) {
                qWarning("[Gateway] 注册帧载荷解析失败，丢弃");
                return;
            }
            m_devices.remove(deviceId);
            session->bindDevice(device.deviceId);
            m_devices.insert(device.deviceId, session);
            emit deviceRegistered(session, device);
            return;
        }
        case monitor::Cmd::Heartbeat: {
            monitor::Device device;
            if (!monitor::parseHeartbeat(reader, device)) {
                qWarning("[Gateway] 心跳载荷解析失败，丢弃");
                return;
            }
            emit deviceHeartbeat(session, deviceId, device);
            return;
        }
        case monitor::Cmd::FrameReport: {
            std::uint64_t ts = 0;
            std::uint32_t frameSeq = 0;
            std::vector<std::uint8_t> jpeg;
            if (!monitor::parseFramePayload(reader, ts, frameSeq, jpeg)) {
                qWarning("[Gateway] 帧载荷解析失败，丢弃");
                return;
            }
            emit deviceFrameReported(session, deviceId, channel, static_cast<qint64>(ts),
                                     frameSeq, QByteArray(reinterpret_cast<const char*>(jpeg.data()),
                                                          static_cast<int>(jpeg.size())));
            return;
        }
        case monitor::Cmd::SegmentReport: {
            monitor::Record record;
            if (!monitor::parseRecord(reader, record)) {
                qWarning("[Gateway] 片段载荷解析失败，丢弃");
                return;
            }
            emit deviceSegmentReported(session, record);
            return;
        }
        case monitor::Cmd::AlertReport: {
            monitor::Alert alert;
            if (!monitor::parseAlert(reader, alert)) {
                qWarning("[Gateway] 告警载荷解析失败，丢弃");
                return;
            }
            emit alertReported(session, alert);
            return;
        }
        case monitor::Cmd::CmdAck: {
            std::uint8_t resultCode = 0;
            std::string  message;
            if (!monitor::parseAck(reader, resultCode, message)) {
                qWarning("[Gateway] 指令 ACK 载荷解析失败，丢弃");
                return;
            }
            emit commandAckReceived(session, seq, resultCode);
            return;
        }
        default:
            qWarning("[Gateway] 设备侧未处理命令码 0x%04X，丢弃", cmdRaw);
            return;
        }
    }

    // 客户端侧分发。目录 / 订阅 / 回放 / 告警确认的载荷结构在对应模块落地时补序列化；
    // 本批仅取帧头字段，时间戳 / alarmId 等载荷字段先占位。
    switch (cmd) {
    case monitor::Cmd::DeviceListQuery:
        emit deviceListQueryReceived(session, seq);
        return;
    case monitor::Cmd::Subscribe:
        emit subscribeRequested(session, deviceId, channel, seq);
        return;
    case monitor::Cmd::Unsubscribe:
        emit unsubscribeRequested(session, deviceId, channel, seq);
        return;
    case monitor::Cmd::PlaybackQuery: {
        std::uint32_t qDeviceId = 0;
        std::uint8_t  qChannel = 0;
        std::uint64_t qStart = 0;
        std::uint64_t qEnd = 0;
        if (!monitor::parsePlaybackQuery(reader, qDeviceId, qChannel, qStart, qEnd)) {
            qWarning("[Gateway] 回放查询载荷解析失败，丢弃");
            return;
        }
        emit playbackQueryReceived(session, qDeviceId, qChannel, static_cast<qint64>(qStart),
                                  static_cast<qint64>(qEnd), seq);
        return;
    }
    case monitor::Cmd::AlertAck: {
        std::uint32_t alarmId = 0;
        std::uint8_t ackStatus = 0;
        if (!monitor::parseAlertAck(reader, alarmId, ackStatus)) {
            qWarning("[Gateway] 告警确认载荷解析失败，丢弃");
            return;
        }
        emit alertAckReceived(session, alarmId, seq);
        return;
    }
    case monitor::Cmd::ConfigApply: {
        monitor::Config config;
        if (!monitor::parseConfig(reader, config)) {
            qWarning("[Gateway] 配置载荷解析失败，丢弃");
            return;
        }
        emit configApplyReceived(session, config.deviceId, config, seq);
        return;
    }
    default:
        qWarning("[Gateway] 客户端侧未处理命令码 0x%04X，丢弃", cmdRaw);
        return;
    }
}

void Gateway::onSessionClosed(Session* session)
{
    const auto role = removeSession(session);

    if (role == monitor::SessionRole::Device) {
        emit deviceOffline(session->deviceId(), 2); // 2 异常断开
    } else if (role == monitor::SessionRole::Client) {
        emit clientDisconnected(session);
    }

    emit sessionClosed(session);
}

void Gateway::scanHeartbeatTimeout()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    std::vector<Session*> expired;

    for (auto it = m_devices.begin(); it != m_devices.end(); ++it) {
        Session* s = it.value();
        if (now - s->lastActiveTs() > static_cast<qint64>(monitor::HEARTBEAT_TIMEOUT_MS)) {
            expired.push_back(s);
        }
    }

    for (Session* s : expired) {
        m_devices.remove(s->deviceId());
        emit deviceOffline(s->deviceId(), 1); // 1 心跳超时
        s->close();
    }
}

monitor::SessionRole Gateway::classifyRole(monitor::Cmd cmd)
{
    switch (cmd) {
    case monitor::Cmd::DeviceRegister:
    case monitor::Cmd::Heartbeat:
    case monitor::Cmd::FrameReport:
    case monitor::Cmd::SegmentReport:
    case monitor::Cmd::AlertReport:
    case monitor::Cmd::CmdAck:
        return monitor::SessionRole::Device;
    case monitor::Cmd::DeviceListQuery:
    case monitor::Cmd::Subscribe:
    case monitor::Cmd::Unsubscribe:
    case monitor::Cmd::PlaybackQuery:
    case monitor::Cmd::AlertAck:
    case monitor::Cmd::ConfigApply:
        return monitor::SessionRole::Client;
    default:
        return monitor::SessionRole::Unknown;
    }
}

monitor::SessionRole Gateway::removeSession(Session* session)
{
    const auto role = session->role();
    if (role == monitor::SessionRole::Device) {
        m_devices.remove(session->deviceId());
    } else if (role == monitor::SessionRole::Client) {
        m_clients.removeAll(session);
    }
    return role;
}

} // namespace platform
