#include "platform/session.h"

#include <QAbstractSocket>
#include <QDateTime>
#include <QTcpSocket>

#include <atomic>

namespace platform {

namespace {
// 进程内会话号自增起点 1；0 保留给 SEQ_INVALID 口径。
std::atomic<quint32> g_nextSessionId{1};
} // namespace

Session::Session(QTcpSocket* socket, QObject* parent)
    : QObject(parent), m_socket(socket)
{
    m_socket->setParent(this); // socket 随 Session 对象树回收
    m_sessionId = nextSessionId();
    touch();

    connect(m_socket, &QTcpSocket::readyRead, this, &Session::onReadyRead);
    connect(m_socket, &QTcpSocket::disconnected, this, &Session::onDisconnected);
    connect(m_socket, &QAbstractSocket::errorOccurred, this, &Session::onSocketError);
}

Session::~Session() = default;

void Session::send(monitor::Cmd cmd, quint32 deviceId, quint8 channel, quint32 seq,
                   const std::vector<std::uint8_t>& payload)
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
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

void Session::close()
{
    if (m_socket) {
        m_socket->disconnectFromHost();
    }
}

void Session::setRole(monitor::SessionRole role)
{
    m_role = role;
}

void Session::bindDevice(quint32 deviceId)
{
    m_deviceId = deviceId;
}

QString Session::peerAddress() const
{
    return m_socket ? m_socket->peerAddress().toString() : QString();
}

quint16 Session::peerPort() const
{
    return m_socket ? m_socket->peerPort() : 0;
}

void Session::touch()
{
    m_lastActiveTs = QDateTime::currentMSecsSinceEpoch();
}

bool Session::isConnected() const
{
    return m_socket && m_socket->state() == QAbstractSocket::ConnectedState;
}

void Session::onReadyRead()
{
    const QByteArray data = m_socket->readAll();
    if (data.isEmpty()) {
        return;
    }
    m_reassembler.feed(reinterpret_cast<const std::uint8_t*>(data.constData()),
                       static_cast<std::size_t>(data.size()));

    monitor::DecodedFrame frame;
    while (m_reassembler.pollFrame(frame)) {
        touch(); // 任一完整帧到达都刷新活跃时间
        emit frameReceived(frame.cmd, frame.deviceId, frame.channel, frame.seq,
                           frame.payload, this);
    }
}

void Session::onDisconnected()
{
    // 复位上一条连接残留的半包 / 残字节，避免与后续字节拼接错位。
    m_reassembler.reset();
    emit closed(this);
}

void Session::onSocketError(QAbstractSocket::SocketError /*error*/)
{
    // 错误最终收敛到 disconnected；此处不重复处理，断开清理统一走 onDisconnected。
}

quint32 Session::nextSessionId()
{
    return g_nextSessionId.fetch_add(1, std::memory_order_relaxed);
}

} // namespace platform
