#include "device_simulator/reporter.h"

#include <QDebug>
#include <QHostAddress>
#include <QTcpSocket>
#include <QTimer>

#include <algorithm>

#include "monitor/PayloadCodec.h"
#include "monitor/ProtocolConfig.h"
#include "monitor/ProtocolDefs.h"

namespace devsim {

namespace {
constexpr int  kReconnectIntervalMs  = 2000; // 固定重连间隔（W3 默认口径，不做指数退避）
constexpr std::size_t kMaxPendingAlerts = 32; // 待确认 / 待补发告警队列上限，超出丢最旧
} // namespace

Reporter::Reporter(QObject* parent)
    : QObject(parent)
{
    m_socket = new QTcpSocket(this);
    m_heartbeatTimer = new QTimer(this);
    m_reconnectTimer = new QTimer(this);

    m_heartbeatTimer->setInterval(monitor::HEARTBEAT_INTERVAL_MS);
    m_reconnectTimer->setInterval(kReconnectIntervalMs);
    m_reconnectTimer->setSingleShot(true);

    connect(m_socket, &QTcpSocket::connected, this, &Reporter::onConnected);
    connect(m_socket, &QTcpSocket::disconnected, this, &Reporter::onDisconnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &Reporter::onReadyRead);
    connect(m_socket, &QTcpSocket::errorOccurred, this, &Reporter::onSocketError);
    connect(m_heartbeatTimer, &QTimer::timeout, this, &Reporter::onHeartbeatTimeout);
    connect(m_reconnectTimer, &QTimer::timeout, this, &Reporter::onReconnectTimeout);
}

Reporter::~Reporter() = default;

void Reporter::connectTo(const QString& host, quint16 port)
{
    m_host = host;
    m_port = port;
    m_reconnectTimer->stop();
    m_sequence.reset(); // 新连接序号独立从 1 起
    enterState(State::Connecting);
    m_socket->connectToHost(m_host, m_port);
}

void Reporter::disconnectFrom()
{
    m_reconnectTimer->stop();
    stopHeartbeat();
    m_autoReconnect = false; // 主动断开不再重连
    m_socket->disconnectFromHost();
    enterState(State::Idle);
}

void Reporter::registerDevice(const monitor::Device& device)
{
    m_registeredDevice = device;

    // 尚未连接：仅缓存设备，待 onConnected 后自动重注册。
    if (m_socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }

    const auto payload = monitor::serializeDevice(device);
    const quint32 seq = m_sequence.next();
    m_pendingRegisterSeq = seq;
    sendRaw(monitor::Cmd::DeviceRegister, device.deviceId, device.channel, seq, payload);
}

void Reporter::sendHeartbeat()
{
    if (m_state != State::Registered) {
        return;
    }
    const auto payload = monitor::serializeHeartbeat(m_registeredDevice);
    sendRaw(monitor::Cmd::Heartbeat, m_deviceId, m_registeredDevice.channel,
            m_sequence.next(), payload);
}

void Reporter::sendFrame(quint32 deviceId, quint8 channel, const QByteArray& jpegBytes,
                         qint64 ts, quint32 seq)
{
    if (m_state != State::Registered) {
        return;
    }
    const auto payload = monitor::serializeFramePayload(
        static_cast<std::uint64_t>(ts), seq,
        reinterpret_cast<const std::uint8_t*>(jpegBytes.constData()),
        static_cast<std::size_t>(jpegBytes.size()));
    if (payload.empty()) {
        return; // 帧长越上限，序列化已拒绝，不组帧
    }
    sendRaw(monitor::Cmd::FrameReport, deviceId, channel, m_sequence.next(), payload);
}

void Reporter::sendSegment(quint32 deviceId, quint8 channel, const monitor::Record& record)
{
    if (m_state != State::Registered) {
        return;
    }
    const auto payload = monitor::serializeRecord(record);
    if (payload.empty()) {
        return;
    }
    sendRaw(monitor::Cmd::SegmentReport, deviceId, channel, m_sequence.next(), payload);
}

void Reporter::sendAlert(const monitor::Alert& alert)
{
    const auto payload = monitor::serializeAlert(alert);
    if (payload.empty()) {
        return;
    }

    // 未进入 Registered：告警属关键事件，不丢弃，入有界队列待重连重注册后补发。
    if (m_state != State::Registered) {
        enqueueAlert(alert, monitor::SEQ_INVALID);
        return;
    }

    const quint32 seq = m_sequence.next();
    sendRaw(monitor::Cmd::AlertReport, alert.deviceId, alert.channel, seq, payload);
    enqueueAlert(alert, seq);
}

void Reporter::enqueueAlert(const monitor::Alert& alert, quint32 seq)
{
    if (m_pendingAlerts.size() >= kMaxPendingAlerts) {
        qWarning("[Reporter] pending alerts full (%zu), drop oldest alarmId=%u",
                 kMaxPendingAlerts, m_pendingAlerts.front().alert.alarmId);
        m_pendingAlerts.erase(m_pendingAlerts.begin());
    }
    m_pendingAlerts.push_back(PendingAlert{seq, alert});
}

void Reporter::flushPendingAlerts()
{
    for (auto& item : m_pendingAlerts) {
        const auto payload = monitor::serializeAlert(item.alert);
        if (payload.empty()) {
            continue;
        }
        const quint32 seq = m_sequence.next();
        sendRaw(monitor::Cmd::AlertReport, item.alert.deviceId, item.alert.channel,
                seq, payload);
        item.seq = seq;
    }
}

void Reporter::ackCommand(quint32 seq, quint8 resultCode, const QString& message)
{
    const auto payload =
        monitor::serializeAck(resultCode, message.toStdString());
    sendRaw(monitor::Cmd::CmdAck, m_deviceId, m_registeredDevice.channel, seq, payload);
}

void Reporter::setAutoReconnect(bool enabled)
{
    m_autoReconnect = enabled;
    if (!enabled) {
        m_reconnectTimer->stop();
    }
}

void Reporter::onConnected()
{
    m_reconnectTimer->stop();
    enterState(State::Connected);
    emit platformConnected();

    // 断线重连后用缓存设备自动重新注册。
    if (m_registeredDevice.deviceId != 0 || !m_registeredDevice.name.empty()) {
        registerDevice(m_registeredDevice);
    }
}

void Reporter::onDisconnected()
{
    stopHeartbeat();
    // 复位上一条连接残留：清掉拆包器半包/残字节，避免与新连接帧头拼接错位；
    // 注册配对与旧设备号一并失效，待新连接重新注册覆盖。
    m_reassembler.reset();
    m_pendingRegisterSeq = monitor::SEQ_INVALID;
    m_deviceId = 0;
    m_registered = false;
    enterState(State::Idle);
    emit platformDisconnected();

    if (m_autoReconnect && !m_host.isEmpty()) {
        m_reconnectTimer->start();
    }
}

void Reporter::onReadyRead()
{
    const QByteArray data = m_socket->readAll();
    if (data.isEmpty()) {
        return;
    }
    m_reassembler.feed(reinterpret_cast<const std::uint8_t*>(data.constData()),
                       static_cast<std::size_t>(data.size()));

    monitor::DecodedFrame frame;
    while (m_reassembler.pollFrame(frame)) {
        handleFrame(frame);
    }
}

void Reporter::onSocketError(QAbstractSocket::SocketError /*error*/)
{
    // 错误最终收敛到 disconnected / UnconnectedState，重连由 onDisconnected 兜底；
    // 此处不重复起定时器，避免两条路径并发触发。
}

void Reporter::onHeartbeatTimeout()
{
    sendHeartbeat();
}

void Reporter::onReconnectTimeout()
{
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        return;
    }
    m_sequence.reset(); // 重连后序号重置
    enterState(State::Connecting);
    m_socket->connectToHost(m_host, m_port);
}

void Reporter::enterState(State s)
{
    m_state = s;
}

void Reporter::sendRaw(monitor::Cmd cmd, quint32 deviceId, quint8 channel,
                       quint32 seq, const std::vector<std::uint8_t>& payload)
{
    if (m_socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    const auto frame = monitor::encodeFrame(static_cast<std::uint16_t>(cmd),
                                            deviceId, channel, seq, payload);
    if (frame.empty()) {
        return;
    }
    m_socket->write(reinterpret_cast<const char*>(frame.data()),
                    static_cast<qint64>(frame.size()));
}

void Reporter::handleFrame(const monitor::DecodedFrame& frame)
{
    switch (frame.cmd) {
    case static_cast<std::uint16_t>(monitor::Cmd::RegisterAck):
        handleRegisterAck(frame);
        break;
    case static_cast<std::uint16_t>(monitor::Cmd::CmdPush):
        handleCmdPush(frame);
        break;
    case static_cast<std::uint16_t>(monitor::Cmd::CmdAck):
        // 平台对告警上报的应答（契约 3.2 告警回 0x0020），按 seq 配对待确认告警。
        handleAlertAck(frame);
        break;
    default:
        break;
    }
}

void Reporter::handleRegisterAck(const monitor::DecodedFrame& frame)
{
    monitor::Reader reader(frame.payload.data(), frame.payload.size());
    std::uint32_t deviceId = 0;
    std::uint8_t  resultCode = 0;
    if (!monitor::parseRegisterAck(reader, deviceId, resultCode)) {
        return;
    }

    m_deviceId = deviceId;
    m_registered = (resultCode == static_cast<std::uint8_t>(monitor::ResultCode::Ok));
    m_pendingRegisterSeq = monitor::SEQ_INVALID;

    if (m_registered) {
        enterState(State::Registered);
        startHeartbeat();
        flushPendingAlerts(); // 重连重注册成功，补发断连期间缓存的未确认告警
    }
    emit registered(deviceId, resultCode);
}

void Reporter::handleCmdPush(const monitor::DecodedFrame& frame)
{
    monitor::Reader reader(frame.payload.data(), frame.payload.size());
    monitor::Config cfg;
    if (!monitor::parseConfig(reader, cfg)) {
        // 载荷非法：回 BadParam ACK，seq 回填原指令序号。
        ackCommand(frame.seq, static_cast<std::uint8_t>(monitor::ResultCode::BadParam),
                   QStringLiteral("bad config payload"));
        return;
    }

    emit configReceived(cfg);
    // cmdType 暂占位 0：指令类型枚举待 W6 ConfigCenter 定义后细化。
    emit commandReceived(frame.seq, 0, cfg);
    ackCommand(frame.seq, static_cast<std::uint8_t>(monitor::ResultCode::Ok));
}

void Reporter::handleAlertAck(const monitor::DecodedFrame& frame)
{
    monitor::Reader reader(frame.payload.data(), frame.payload.size());
    std::uint8_t resultCode = 0;
    std::string  message;
    if (!monitor::parseAck(reader, resultCode, message)) {
        return;
    }

    const bool ok = (resultCode == static_cast<std::uint8_t>(monitor::ResultCode::Ok));
    const auto it = std::find_if(m_pendingAlerts.begin(), m_pendingAlerts.end(),
                                 [&](const PendingAlert& p) { return p.seq == frame.seq; });
    if (it == m_pendingAlerts.end()) {
        return; // 未配对：已出队或补发后旧 seq 应答，忽略。
    }

    const quint32 alarmId = it->alert.alarmId;
    m_pendingAlerts.erase(it);
    emit alertSent(alarmId, ok);
}

void Reporter::startHeartbeat()
{
    if (!m_heartbeatTimer->isActive()) {
        m_heartbeatTimer->start();
    }
}

void Reporter::stopHeartbeat()
{
    if (m_heartbeatTimer->isActive()) {
        m_heartbeatTimer->stop();
    }
}

} // namespace devsim
