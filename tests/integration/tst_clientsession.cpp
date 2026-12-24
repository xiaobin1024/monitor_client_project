// TC-INT-CSES：客户端 ClientSession 网络接入层本地回环集成测试
//
// 进程内起一个 QTcpServer 桩（监听 127.0.0.1:0，系统分配端口）：被测 ClientSession
// 主动连接桩侧监听端口；桩侧 accepted 的 socket 作为对端，向下发字节喂 ClientSession
// 拆包，并回收 ClientSession.send 上行的帧。覆盖连接建立、下行拆包（完整 / 粘包 /
// 半包）、上行组帧、主动与异常断线、未连接发包空操作。
#include <chrono>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>
#include <QCoreApplication>
#include <QEventLoop>
#include <QHostAddress>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>

#include "client/clientsession.h"
#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"

using namespace monitor;
using client::ClientSession;

namespace {

// 桩侧收集到的一条上行帧。
struct CapturedFrame {
    quint16                   cmd = 0;
    quint32                   deviceId = 0;
    quint8                    channel = 0;
    quint32                   seq = 0;
    std::vector<std::uint8_t> payload;
};

// 本地回环桩：服务端监听，accepted 的 peer 作对端句柄；ClientSession 主动连上来。
class ClientLoopbackStub : public QObject {
    Q_OBJECT
public:
    explicit ClientLoopbackStub(QObject* parent = nullptr) : QObject(parent)
    {
        server_ = new QTcpServer(this);
        connect(server_, &QTcpServer::newConnection, this, &ClientLoopbackStub::onNewConnection);
    }

    bool listen() { return server_->listen(QHostAddress::LocalHost, 0); }
    quint16 port() const { return server_->serverPort(); }

    // 等桩侧 accept 完成（peer_ 就绪）。
    bool waitForPeer(std::chrono::milliseconds timeout)
    {
        if (peer_) {
            return true;
        }
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        connect(this, &ClientLoopbackStub::peerArrived, &loop, &QEventLoop::quit);
        timer.start(static_cast<int>(timeout.count()));
        loop.exec();
        return peer_ != nullptr;
    }

    QTcpSocket* peer() const { return peer_; }

    // 经 peer 向 ClientSession 原样写入一段字节（下行）。
    void writeToPeer(const QByteArray& bytes)
    {
        if (!peer_ || bytes.isEmpty()) {
            return;
        }
        peer_->write(bytes);
        peer_->flush();
    }

    void closePeer()
    {
        if (peer_) {
            peer_->close();
            peer_ = nullptr;
        }
    }

    // 取走 peer 侧缓存的上行帧；缓冲为空时阻塞到首帧到达或超时。
    std::vector<CapturedFrame> takeUpstreamFrames(std::chrono::milliseconds timeout)
    {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        connect(this, &ClientLoopbackStub::upstreamArrived, &loop, &QEventLoop::quit);
        timer.start(static_cast<int>(timeout.count()));
        if (upstreamFrames_.empty()) {
            loop.exec();
        }
        auto out = std::move(upstreamFrames_);
        upstreamFrames_.clear();
        return out;
    }

private slots:
    void onNewConnection()
    {
        peer_ = server_->nextPendingConnection();
        connect(peer_, &QTcpSocket::readyRead, this, &ClientLoopbackStub::onPeerReadyRead);
        emit peerArrived();
    }

    void onPeerReadyRead()
    {
        const QByteArray data = peer_->readAll();
        if (data.isEmpty()) {
            return;
        }
        peerReassembler_.feed(reinterpret_cast<const std::uint8_t*>(data.constData()),
                              static_cast<std::size_t>(data.size()));
        DecodedFrame frame;
        while (peerReassembler_.pollFrame(frame)) {
            upstreamFrames_.push_back(CapturedFrame{frame.cmd, frame.deviceId,
                                                    frame.channel, frame.seq, frame.payload});
        }
        emit upstreamArrived();
    }

signals:
    void peerArrived();
    void upstreamArrived();

private:
    QTcpServer*               server_ = nullptr;
    QTcpSocket*               peer_ = nullptr;
    FrameReassembler          peerReassembler_;
    std::vector<CapturedFrame> upstreamFrames_;
};

// 组一帧并转 QByteArray（供桩侧下发 ClientSession）。
QByteArray makeFrame(Cmd cmd, std::uint32_t deviceId, std::uint8_t channel,
                     std::uint32_t seq, const std::vector<std::uint8_t>& payload)
{
    const auto frame = encodeFrame(static_cast<std::uint16_t>(cmd),
                                   deviceId, channel, seq, payload);
    return QByteArray(reinterpret_cast<const char*>(frame.data()),
                      static_cast<int>(frame.size()));
}

std::vector<std::uint8_t> bytesOf(std::initializer_list<int> vals)
{
    std::vector<std::uint8_t> out;
    out.reserve(vals.size());
    for (int v : vals) {
        out.push_back(static_cast<std::uint8_t>(v));
    }
    return out;
}

// 等 captured 达到 n 条；返回当前是否已满足。
bool waitCaptured(const ClientSession& session, std::vector<CapturedFrame>& captured,
                  std::size_t n, std::chrono::milliseconds timeout)
{
    if (captured.size() >= n) {
        return true;
    }
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&session, &ClientSession::frameReceived, &loop, &QEventLoop::quit);
    timer.start(static_cast<int>(timeout.count()));
    loop.exec();
    return captured.size() >= n;
}

// 发起连接并等待 connected 信号。
bool connectAndWait(ClientSession& session, const QString& host, quint16 port,
                    std::chrono::milliseconds timeout)
{
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&session, &ClientSession::connected, &loop, &QEventLoop::quit);
    session.connectTo(host, port);
    timer.start(static_cast<int>(timeout.count()));
    if (!session.isConnected()) {
        loop.exec();
    }
    return session.isConnected();
}

// 等待 disconnected 信号。
bool waitDisconnected(ClientSession& session, std::chrono::milliseconds timeout)
{
    if (!session.isConnected()) {
        return true;
    }
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&session, &ClientSession::disconnected, &loop, &QEventLoop::quit);
    timer.start(static_cast<int>(timeout.count()));
    if (session.isConnected()) {
        loop.exec();
    }
    return !session.isConnected();
}

} // namespace

// TC-INT-CSES-001：主动连接建立，状态与对端地址可取
TEST(ClientSession, ConnectEstablishesConnection)
{
    ClientLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    EXPECT_TRUE(session.isConnected());
    EXPECT_FALSE(session.peerAddress().isEmpty());
    EXPECT_NE(session.peerPort(), 0u);
}

// TC-INT-CSES-002：下行完整帧拆包，帧头与载荷字段一致
TEST(ClientSession, DownlinkFullFrameEmittedWithFields)
{
    ClientLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    std::vector<CapturedFrame> captured;
    QObject::connect(&session, &ClientSession::frameReceived, &session,
            [&](quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                const std::vector<std::uint8_t>& payload) {
                captured.push_back(CapturedFrame{cmd, deviceId, channel, seq, payload});
            });

    const auto payload = bytesOf({0x01, 0x02, 0x03});
    stub.writeToPeer(makeFrame(Cmd::DeviceListResp, 1001, 2, 11, payload));

    ASSERT_TRUE(waitCaptured(session, captured, 1, std::chrono::milliseconds(3000)));
    ASSERT_EQ(captured.size(), 1u);
    const auto& f = captured[0];
    EXPECT_EQ(f.cmd, static_cast<std::uint16_t>(Cmd::DeviceListResp));
    EXPECT_EQ(f.deviceId, 1001u);
    EXPECT_EQ(f.channel, 2u);
    EXPECT_EQ(f.seq, 11u);
    EXPECT_EQ(f.payload, payload);
}

// TC-INT-CSES-003：粘包拆分为两帧，次序与字段正确
TEST(ClientSession, CoalescedBytesSplitIntoTwoFrames)
{
    ClientLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    std::vector<CapturedFrame> captured;
    QObject::connect(&session, &ClientSession::frameReceived, &session,
            [&](quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                const std::vector<std::uint8_t>& payload) {
                captured.push_back(CapturedFrame{cmd, deviceId, channel, seq, payload});
            });

    const auto f1 = makeFrame(Cmd::DeviceListResp, 1001, 1, 21, bytesOf({0x0A}));
    const auto f2 = makeFrame(Cmd::FrameDispatch, 1001, 1, 22, bytesOf({0x0B, 0x0C}));
    stub.writeToPeer(f1 + f2);

    ASSERT_TRUE(waitCaptured(session, captured, 2, std::chrono::milliseconds(3000)));
    ASSERT_EQ(captured.size(), 2u);
    EXPECT_EQ(captured[0].cmd, static_cast<std::uint16_t>(Cmd::DeviceListResp));
    EXPECT_EQ(captured[0].seq, 21u);
    EXPECT_EQ(captured[1].cmd, static_cast<std::uint16_t>(Cmd::FrameDispatch));
    EXPECT_EQ(captured[1].seq, 22u);
}

// TC-INT-CSES-004：半包补齐后才出帧
TEST(ClientSession, HalfFrameCompletesThenEmits)
{
    ClientLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    std::vector<CapturedFrame> captured;
    QObject::connect(&session, &ClientSession::frameReceived, &session,
            [&](quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                const std::vector<std::uint8_t>& payload) {
                captured.push_back(CapturedFrame{cmd, deviceId, channel, seq, payload});
            });

    const auto full = makeFrame(Cmd::DeviceListResp, 1001, 1, 31, bytesOf({0x0D, 0x0E}));
    const int half = full.size() / 2;
    stub.writeToPeer(full.left(half));

    QTest::qWait(300);
    EXPECT_TRUE(captured.empty());

    stub.writeToPeer(full.mid(half));
    ASSERT_TRUE(waitCaptured(session, captured, 1, std::chrono::milliseconds(3000)));
    ASSERT_EQ(captured.size(), 1u);
    EXPECT_EQ(captured[0].cmd, static_cast<std::uint16_t>(Cmd::DeviceListResp));
    EXPECT_EQ(captured[0].seq, 31u);
}

// TC-INT-CSES-005：send 组帧上行，桩侧收到完整帧且载荷一致
TEST(ClientSession, SendFrameUpstreamReceivedByPeer)
{
    ClientLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    const auto payload = bytesOf({0x21, 0x22, 0x23, 0x24});
    session.send(Cmd::DeviceListQuery, 0, 0, 41, payload);

    const auto frames = stub.takeUpstreamFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::DeviceListQuery));
    EXPECT_EQ(frames[0].deviceId, 0u);
    EXPECT_EQ(frames[0].channel, 0u);
    EXPECT_EQ(frames[0].seq, 41u);
    EXPECT_EQ(frames[0].payload, payload);
}

// TC-INT-CSES-006：主动断开触发 disconnected，连接状态复位
TEST(ClientSession, DisconnectEmitsAndStateReset)
{
    ClientLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    bool disconnected = false;
    QObject::connect(&session, &ClientSession::disconnected, &session,
                     [&] { disconnected = true; });

    session.disconnectFrom();
    EXPECT_TRUE(waitDisconnected(session, std::chrono::milliseconds(3000)));
    EXPECT_TRUE(disconnected);
    EXPECT_FALSE(session.isConnected());
}

// TC-INT-CSES-007：对端异常断开，客户端收到 disconnected 且状态复位
TEST(ClientSession, PeerClosedEmitsDisconnected)
{
    ClientLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    bool disconnected = false;
    QObject::connect(&session, &ClientSession::disconnected, &session,
                     [&] { disconnected = true; });

    stub.closePeer();
    EXPECT_TRUE(waitDisconnected(session, std::chrono::milliseconds(3000)));
    EXPECT_TRUE(disconnected);
    EXPECT_FALSE(session.isConnected());
}

// TC-INT-CSES-008：未连接时 send 为空操作，不崩溃、不写缓冲
TEST(ClientSession, SendWhenNotConnectedIsNoOp)
{
    ClientSession session;
    ASSERT_FALSE(session.isConnected());

    // 未发起连接，send 应直接返回，不产生 socket 写、不崩溃。
    session.send(Cmd::DeviceListQuery, 1001, 1, 51, bytesOf({0x33}));

    EXPECT_FALSE(session.isConnected());
    EXPECT_TRUE(session.peerAddress().isEmpty());
    EXPECT_EQ(session.peerPort(), 0u);
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_clientsession.moc"
