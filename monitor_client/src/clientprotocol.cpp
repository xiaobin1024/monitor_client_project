#include "client/clientprotocol.h"

#include "client/clientsession.h"
#include "monitor/Codec.h"
#include "monitor/PayloadCodec.h"

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVector>

#include <cstring>

namespace client {

ClientProtocol::ClientProtocol(ClientSession* session, QObject* parent)
    : QObject(parent), m_session(session)
{
    if (m_session) {
        connect(m_session, &ClientSession::frameReceived, this,
                &ClientProtocol::onFrameReceived);
        connect(m_session, &ClientSession::disconnected, this,
                &ClientProtocol::onSessionDisconnected);
    }
}

ClientProtocol::~ClientProtocol() = default;

// ---- 上行 ----

void ClientProtocol::queryDeviceList()
{
    if (!m_session || !m_session->isConnected()) {
        return;
    }
    const quint32 seq = nextSeq(PendingKind::DeviceList);
    m_session->send(monitor::Cmd::DeviceListQuery, 0, 0, seq, {});
}

void ClientProtocol::subscribe(quint32 deviceId, quint8 channel)
{
    if (!m_session || !m_session->isConnected()) {
        return;
    }
    const quint32 seq = nextSeq(PendingKind::None);
    m_session->send(monitor::Cmd::Subscribe, deviceId, channel, seq, {});
}

void ClientProtocol::unsubscribe(quint32 deviceId, quint8 channel)
{
    if (!m_session || !m_session->isConnected()) {
        return;
    }
    const quint32 seq = nextSeq(PendingKind::None);
    m_session->send(monitor::Cmd::Unsubscribe, deviceId, channel, seq, {});
}

void ClientProtocol::queryPlayback(quint32 deviceId, quint8 channel, qint64 startTs, qint64 endTs)
{
    if (!m_session || !m_session->isConnected()) {
        return;
    }
    const auto payload = monitor::serializePlaybackQuery(
        deviceId, channel, static_cast<std::uint64_t>(startTs),
        static_cast<std::uint64_t>(endTs));
    const quint32 seq = nextSeq(PendingKind::Playback);
    m_session->send(monitor::Cmd::PlaybackQuery, deviceId, channel, seq, payload);
}

void ClientProtocol::ackAlert(quint32 alarmId, quint8 status)
{
    if (!m_session || !m_session->isConnected()) {
        return;
    }
    const auto payload = monitor::serializeAlertAck(alarmId, status);
    const quint32 seq = nextSeq(PendingKind::None);
    m_session->send(monitor::Cmd::AlertAck, 0, 0, seq, payload);
}

void ClientProtocol::applyConfig(quint32 deviceId, const monitor::Config& config)
{
    if (!m_session || !m_session->isConnected()) {
        return;
    }
    const auto payload = monitor::serializeConfig(config);
    const quint32 seq = nextSeq(PendingKind::Config);
    m_session->send(monitor::Cmd::ConfigApply, deviceId, config.channel, seq, payload);
}

// ---- 下行 ----

void ClientProtocol::onFrameReceived(quint16 cmdRaw, quint32 deviceId, quint8 channel,
                                      quint32 seq, const std::vector<std::uint8_t>& payload)
{
    const monitor::Cmd cmd = static_cast<monitor::Cmd>(cmdRaw);
    monitor::Reader reader(payload.data(), payload.size());

    switch (cmd) {
    case monitor::Cmd::DeviceListResp: {
        std::vector<monitor::Device> list;
        if (!monitor::parseDeviceList(reader, list)) {
            qWarning("[ClientProtocol] 目录应答载荷解析失败，丢弃");
            return;
        }
        QVector<monitor::Device> devices;
        devices.reserve(static_cast<int>(list.size()));
        for (const auto& d : list) {
            devices.push_back(d);
        }
        m_pending.remove(seq);
        emit deviceListReceived(devices);
        return;
    }
    case monitor::Cmd::FrameDispatch: {
        std::uint64_t ts = 0;
        std::uint32_t frameSeq = 0;
        std::vector<std::uint8_t> jpeg;
        if (!monitor::parseFramePayload(reader, ts, frameSeq, jpeg)) {
            qWarning("[ClientProtocol] 实时帧载荷解析失败，丢弃");
            return;
        }
        const QByteArray jpegBytes(reinterpret_cast<const char*>(jpeg.data()),
                                   static_cast<int>(jpeg.size()));
        emit frameDispatchReceived(deviceId, channel, static_cast<qint64>(ts),
                                   frameSeq, jpegBytes);
        return;
    }
    case monitor::Cmd::PlaybackSegment: {
        monitor::PlaybackSegmentPayload seg;
        if (!monitor::parsePlaybackSegment(reader, seg)) {
            qWarning("[ClientProtocol] 回放分片载荷解析失败，丢弃");
            return;
        }
        m_pending.remove(seq);
        emit playbackSegmentReceived(seg);
        return;
    }
    case monitor::Cmd::AlertDispatch: {
        monitor::Alert alert;
        if (!monitor::parseAlert(reader, alert)) {
            qWarning("[ClientProtocol] 告警载荷解析失败，丢弃");
            return;
        }
        emit alertReceived(alert);
        return;
    }
    case monitor::Cmd::ConfigAck: {
        std::uint8_t resultCode = 0;
        std::string message;
        if (!monitor::parseAck(reader, resultCode, message)) {
            qWarning("[ClientProtocol] 配置应答载荷解析失败，丢弃");
            return;
        }
        m_pending.remove(seq);
        emit configAckReceived(deviceId, channel, resultCode,
                               QString::fromStdString(message), seq);
        return;
    }
    default:
        qWarning("[ClientProtocol] 未处理命令码 0x%04X，丢弃", cmdRaw);
        return;
    }
}

void ClientProtocol::onSessionDisconnected()
{
    m_seq.reset();
    m_pending.clear();
}

quint32 ClientProtocol::nextSeq(PendingKind kind)
{
    const quint32 seq = m_seq.next();
    if (kind != PendingKind::None) {
        m_pending.insert(seq, kind);
    }
    return seq;
}

} // namespace client
