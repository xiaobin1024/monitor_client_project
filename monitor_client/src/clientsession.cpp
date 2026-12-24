#include "client/clientsession.h"

#include <QAbstractSocket>
#include <QTcpSocket>

namespace client {

ClientSession::ClientSession(QObject* parent)
    : QObject(parent)
{
    m_socket = new QTcpSocket(this); // socket 随 ClientSession 对象树回收

    connect(m_socket, &QTcpSocket::connected, this, &ClientSession::onConnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &ClientSession::onReadyRead);
    connect(m_socket, &QTcpSocket::disconnected, this, &ClientSession::onDisconnected);
    connect(m_socket, &QAbstractSocket::errorOccurred, this, &ClientSession::onSocketError);
}

ClientSession::~ClientSession() = default;

void ClientSession::connectTo(const QString& host, quint16 port)
{
    // 重复调用先断开旧连接，避免上一条连接的状态 / 半包残留。
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->disconnectFromHost();
    }
    m_socket->connectToHost(host, port);
}

void ClientSession::disconnectFrom()
{
    if (m_socket) {
        m_socket->disconnectFromHost();
    }
}

bool ClientSession::isConnected() const
{
    return m_socket && m_socket->state() == QAbstractSocket::ConnectedState;
}

QString ClientSession::peerAddress() const
{
    return m_socket ? m_socket->peerAddress().toString() : QString();
}

quint16 ClientSession::peerPort() const
{
    return m_socket ? m_socket->peerPort() : 0;
}

void ClientSession::send(monitor::Cmd cmd, quint32 deviceId, quint8 channel, quint32 seq,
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

void ClientSession::onConnected()
{
    emit connected();
}

void ClientSession::onReadyRead()
{
    const QByteArray data = m_socket->readAll();
    if (data.isEmpty()) {
        return;
    }
    m_reassembler.feed(reinterpret_cast<const std::uint8_t*>(data.constData()),
                       static_cast<std::size_t>(data.size()));

    monitor::DecodedFrame frame;
    while (m_reassembler.pollFrame(frame)) {
        emit frameReceived(frame.cmd, frame.deviceId, frame.channel, frame.seq,
                           frame.payload);
    }
}

void ClientSession::onDisconnected()
{
    // 复位上一条连接残留的半包 / 残字节，避免与后续字节拼接错位。
    m_reassembler.reset();
    emit disconnected();
}

void ClientSession::onSocketError(QAbstractSocket::SocketError /*error*/)
{
    // 错误最终收敛到 disconnected；此处不重复处理，断开清理统一走 onDisconnected。
}

} // namespace client
