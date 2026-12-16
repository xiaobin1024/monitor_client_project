// TC-INT-SES：平台 Session 本地回环集成测试
//
// 进程内起一个 QTcpServer 桩（监听 127.0.0.1:0，系统分配端口）：服务端 accepted
// 的 socket 交给 platform::Session 接管；测试侧主动连接的 client socket 作为对端，
// 向下发字节喂 Session 拆包，并回收 Session.send 上行的帧。覆盖单连接接管、完整帧
// 上交、粘包 / 半包 / 坏帧处理、组帧上行、角色与设备号绑定、活跃时间刷新、断开清理。
#include <algorithm>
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

#include "platform/session.h"
#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/PayloadCodec.h"
#include "monitor/ProtocolConfig.h"
#include "monitor/ProtocolDefs.h"

using namespace monitor;
using platform::Session;

namespace {

// 桩侧收集到的一条上交帧。
struct CapturedFrame {
    quint16                   cmd = 0;
    quint32                   deviceId = 0;
    quint8                    channel = 0;
    quint32                   seq = 0;
    std::vector<std::uint8_t> payload;
    Session*                  session = nullptr;
};

// 本地回环桩：一对已连接 socket，服务端侧交 Session，client 侧作对端句柄。
class LoopbackStub : public QObject {
    Q_OBJECT
public:
    explicit LoopbackStub(QObject* parent = nullptr) : QObject(parent)
    {
        server_ = new QTcpServer(this);
        connect(server_, &QTcpServer::newConnection, this, &LoopbackStub::onNewConnection);
    }

    bool listen() { return server_->listen(QHostAddress::LocalHost, 0); }
    quint16 port() const { return server_->serverPort(); }

    // 主动连接桩侧监听端口；返回 client 对端句柄。
    QTcpSocket* connectClient()
    {
        client_ = new QTcpSocket(this);
        connect(client_, &QTcpSocket::readyRead, this, &LoopbackStub::onClientReadyRead);
        connect(client_, &QTcpSocket::disconnected, this, &LoopbackStub::clientDisconnected);
        client_->connectToHost(QHostAddress::LocalHost, server_->serverPort());
        // 等待对端连接真正进入 ConnectedState，避免字节排在 Connecting 队列里。
        client_->waitForConnected(3000);
        return client_;
    }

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
        connect(this, &LoopbackStub::peerArrived, &loop, &QEventLoop::quit);
        timer.start(static_cast<int>(timeout.count()));
        loop.exec();
        return peer_ != nullptr;
    }

    QTcpSocket* peer() const { return peer_; }

    // 取走 client 侧缓存的上行帧；缓冲为空时阻塞到首帧到达或超时。
    std::vector<DecodedFrame> takeClientFrames(std::chrono::milliseconds timeout)
    {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        connect(this, &LoopbackStub::clientFrameArrived, &loop, &QEventLoop::quit);
        timer.start(static_cast<int>(timeout.count()));
        if (clientFrames_.empty()) {
            loop.exec();
        }
        auto out = std::move(clientFrames_);
        clientFrames_.clear();
        return out;
    }

    // 经 client 对端向 Session 原样写入一段字节。
    void writeToPeer(const QByteArray& bytes)
    {
        if (!client_ || bytes.isEmpty()) {
            return;
        }
        client_->write(bytes);
        client_->flush();
    }

    void closePeer()
    {
        if (peer_) {
            peer_->close();
            peer_ = nullptr;
        }
    }

private slots:
    void onNewConnection()
    {
        peer_ = server_->nextPendingConnection();
        emit peerArrived();
    }

    void onClientReadyRead()
    {
        const QByteArray data = client_->readAll();
        if (data.isEmpty()) {
            return;
        }
        clientReassembler_.feed(reinterpret_cast<const std::uint8_t*>(data.constData()),
                               static_cast<std::size_t>(data.size()));
        DecodedFrame frame;
        while (clientReassembler_.pollFrame(frame)) {
            clientFrames_.push_back(frame);
        }
        emit clientFrameArrived();
    }

signals:
    void peerArrived();
    void clientFrameArrived();
    void clientDisconnected();

private:
    QTcpServer*               server_ = nullptr;
    QTcpSocket*               peer_ = nullptr;
    QTcpSocket*               client_ = nullptr;
    FrameReassembler          clientReassembler_;
    std::vector<DecodedFrame> clientFrames_;
};

Device makeDevice(std::uint32_t deviceId, std::uint8_t channel, std::uint16_t fps)
{
    Device d;
    d.deviceId = deviceId;
    d.name = "测试设备";
    d.location = "本机回环";
    d.ip = "127.0.0.1";
    d.channel = channel;
    d.status = DeviceStatus::Online;
    d.fps = fps;
    d.sourceType = SourceType::Virtual;
    d.lastHeartbeat = 0;
    d.alarmFlag = 0;
    return d;
}

// 组一帧并转 QByteArray（供对端写入 Session）。
QByteArray makeFrame(Cmd cmd, std::uint32_t deviceId, std::uint8_t channel,
                     std::uint32_t seq, const std::vector<std::uint8_t>& payload)
{
    const auto frame = encodeFrame(static_cast<std::uint16_t>(cmd),
                                   deviceId, channel, seq, payload);
    return QByteArray(reinterpret_cast<const char*>(frame.data()),
                      static_cast<int>(frame.size()));
}

// 等待 captured 达到 n 条；返回当前是否已满足。
bool waitCaptured(const Session& session, std::vector<CapturedFrame>& captured,
                  std::size_t n, std::chrono::milliseconds timeout)
{
    if (captured.size() >= n) {
        return true;
    }
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&session, &Session::frameReceived, &loop, &QEventLoop::quit);
    timer.start(static_cast<int>(timeout.count()));
    loop.exec();
    return captured.size() >= n;
}

} // namespace

// TC-INT-SES-001：接管连接与初始状态
TEST(Session, TakeoverAndInitialState)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    stub.connectClient();
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    Session session(stub.peer());

    EXPECT_EQ(session.role(), SessionRole::Unknown);
    EXPECT_EQ(session.deviceId(), SEQ_INVALID);
    EXPECT_TRUE(session.isConnected());
    EXPECT_NE(session.sessionId(), 0u);
    EXPECT_FALSE(session.peerAddress().isEmpty());
    EXPECT_NE(session.peerPort(), 0u);
}

// TC-INT-SES-002：完整帧上交，帧头与载荷字段一致
TEST(Session, FullFrameEmittedWithFields)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    stub.connectClient();
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    Session session(stub.peer());
    std::vector<CapturedFrame> captured;
    QObject::connect(&session, &Session::frameReceived, &session,
            [&](quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                const std::vector<std::uint8_t>& payload, Session* s) {
                captured.push_back(CapturedFrame{cmd, deviceId, channel, seq, payload, s});
            });

    const Device d = makeDevice(3001, 1, 15);
    const auto payload = serializeDevice(d);
    stub.writeToPeer(makeFrame(Cmd::DeviceRegister, 3001, 1, 5, payload));

    ASSERT_TRUE(waitCaptured(session, captured, 1, std::chrono::milliseconds(3000)));
    ASSERT_EQ(captured.size(), 1u);
    const auto& f = captured[0];
    EXPECT_EQ(f.cmd, static_cast<std::uint16_t>(Cmd::DeviceRegister));
    EXPECT_EQ(f.deviceId, 3001u);
    EXPECT_EQ(f.channel, 1u);
    EXPECT_EQ(f.seq, 5u);
    EXPECT_EQ(f.session, &session);

    Reader reader(f.payload.data(), f.payload.size());
    Device out;
    ASSERT_TRUE(parseDevice(reader, out));
    EXPECT_EQ(out.name, d.name);
    EXPECT_EQ(out.fps, d.fps);
}

// TC-INT-SES-003：粘包拆分为两帧，次序与字段正确
TEST(Session, CoalescedBytesSplitIntoTwoFrames)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    stub.connectClient();
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    Session session(stub.peer());
    std::vector<CapturedFrame> captured;
    QObject::connect(&session, &Session::frameReceived, &session,
            [&](quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                const std::vector<std::uint8_t>& payload, Session* s) {
                captured.push_back(CapturedFrame{cmd, deviceId, channel, seq, payload, s});
            });

    const Device d = makeDevice(3001, 1, 15);
    const auto hb = makeFrame(Cmd::Heartbeat, 3001, 1, 6, serializeHeartbeat(d));
    const QByteArray jpeg(16, char(0xAB));
    const auto fr = makeFrame(Cmd::FrameReport, 3001, 1, 7,
                              serializeFramePayload(1734153600123ull, 7,
                                  reinterpret_cast<const std::uint8_t*>(jpeg.constData()),
                                  static_cast<std::size_t>(jpeg.size())));

    stub.writeToPeer(hb + fr);

    ASSERT_TRUE(waitCaptured(session, captured, 2, std::chrono::milliseconds(3000)));
    ASSERT_EQ(captured.size(), 2u);
    EXPECT_EQ(captured[0].cmd, static_cast<std::uint16_t>(Cmd::Heartbeat));
    EXPECT_EQ(captured[0].seq, 6u);
    EXPECT_EQ(captured[1].cmd, static_cast<std::uint16_t>(Cmd::FrameReport));
    EXPECT_EQ(captured[1].seq, 7u);
}

// TC-INT-SES-004：半包补齐后才出帧
TEST(Session, HalfFrameCompletesThenEmits)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    stub.connectClient();
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    Session session(stub.peer());
    std::vector<CapturedFrame> captured;
    QObject::connect(&session, &Session::frameReceived, &session,
            [&](quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                const std::vector<std::uint8_t>& payload, Session* s) {
                captured.push_back(CapturedFrame{cmd, deviceId, channel, seq, payload, s});
            });

    const Device d = makeDevice(3001, 1, 15);
    const auto full = makeFrame(Cmd::Heartbeat, 3001, 1, 9, serializeHeartbeat(d));
    const int half = full.size() / 2;
    stub.writeToPeer(full.left(half));

    QTest::qWait(300);
    EXPECT_TRUE(captured.empty());

    stub.writeToPeer(full.mid(half));
    ASSERT_TRUE(waitCaptured(session, captured, 1, std::chrono::milliseconds(3000)));
    ASSERT_EQ(captured.size(), 1u);
    EXPECT_EQ(captured[0].cmd, static_cast<std::uint16_t>(Cmd::Heartbeat));
    EXPECT_EQ(captured[0].seq, 9u);
}

// TC-INT-SES-005：坏帧丢弃，不影响后续好帧
TEST(Session, CorruptFrameDroppedGoodFrameStillParsed)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    stub.connectClient();
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    Session session(stub.peer());
    std::vector<CapturedFrame> captured;
    QObject::connect(&session, &Session::frameReceived, &session,
            [&](quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                const std::vector<std::uint8_t>& payload, Session* s) {
                captured.push_back(CapturedFrame{cmd, deviceId, channel, seq, payload, s});
            });

    // 篡改最后一字节（CRC 低字节），构成校验失败坏帧。
    const Device d = makeDevice(3001, 1, 15);
    auto bad = makeFrame(Cmd::Heartbeat, 3001, 1, 10, serializeHeartbeat(d));
    bad[bad.size() - 1] = static_cast<char>(bad[bad.size() - 1] ^ 0xFF);
    stub.writeToPeer(bad);

    QTest::qWait(300);
    EXPECT_TRUE(captured.empty());

    const auto good = makeFrame(Cmd::Heartbeat, 3001, 1, 11, serializeHeartbeat(d));
    stub.writeToPeer(good);
    ASSERT_TRUE(waitCaptured(session, captured, 1, std::chrono::milliseconds(3000)));
    ASSERT_EQ(captured.size(), 1u);
    EXPECT_EQ(captured[0].cmd, static_cast<std::uint16_t>(Cmd::Heartbeat));
    EXPECT_EQ(captured[0].seq, 11u);
}

// TC-INT-SES-006：send 组帧上行，桩侧收到完整帧且载荷一致
TEST(Session, SendFrameUpstreamReceivedByPeer)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    stub.connectClient();
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    Session session(stub.peer());

    const QByteArray jpeg(16, char(0x11));
    const auto payload = serializeFramePayload(1734153600123ull, 8,
        reinterpret_cast<const std::uint8_t*>(jpeg.constData()),
        static_cast<std::size_t>(jpeg.size()));
    session.send(Cmd::FrameReport, 3001, 1, 8, payload);

    const auto frames = stub.takeClientFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::FrameReport));
    EXPECT_EQ(frames[0].deviceId, 3001u);
    EXPECT_EQ(frames[0].channel, 1u);
    EXPECT_EQ(frames[0].seq, 8u);

    Reader reader(frames[0].payload.data(), frames[0].payload.size());
    std::uint64_t outTs = 0;
    std::uint32_t outFrameSeq = 0;
    std::vector<std::uint8_t> outData;
    ASSERT_TRUE(parseFramePayload(reader, outTs, outFrameSeq, outData));
    EXPECT_EQ(outTs, 1734153600123ull);
    EXPECT_EQ(outFrameSeq, 8u);
    ASSERT_EQ(outData.size(), 16u);
}

// TC-INT-SES-007：角色与设备号绑定
TEST(Session, RoleAndDeviceBinding)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    stub.connectClient();
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    Session session(stub.peer());

    EXPECT_EQ(session.role(), SessionRole::Unknown);
    EXPECT_EQ(session.deviceId(), SEQ_INVALID);

    session.setRole(SessionRole::Device);
    session.bindDevice(3001);
    EXPECT_EQ(session.role(), SessionRole::Device);
    EXPECT_EQ(session.deviceId(), 3001u);
}

// TC-INT-SES-008：touch 刷新活跃时间，单调不减
TEST(Session, TouchRefreshesLastActiveTs)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    stub.connectClient();
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    Session session(stub.peer());

    const qint64 before = session.lastActiveTs();
    QTest::qWait(30);
    session.touch();
    const qint64 after = session.lastActiveTs();
    EXPECT_GE(after, before);
}

// TC-INT-SES-009：断开触发 closed 并复位半包缓冲
TEST(Session, ClosedEmittedAndBufferReset)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    QTcpSocket* client = stub.connectClient();
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    Session session(stub.peer());
    std::vector<CapturedFrame> captured;
    QObject::connect(&session, &Session::frameReceived, &session,
            [&](quint16 cmd, quint32 deviceId, quint8 channel, quint32 seq,
                const std::vector<std::uint8_t>& payload, Session* s) {
                captured.push_back(CapturedFrame{cmd, deviceId, channel, seq, payload, s});
            });

    // 先注入半包，随后断开。
    const Device d = makeDevice(3001, 1, 15);
    const auto full = makeFrame(Cmd::Heartbeat, 3001, 1, 12, serializeHeartbeat(d));
    client->write(full.left(full.size() / 2));
    client->flush();

    bool closed = false;
    QEventLoop closedLoop;
    QTimer closedTimer;
    closedTimer.setSingleShot(true);
    QObject::connect(&closedTimer, &QTimer::timeout, &closedLoop, &QEventLoop::quit);
    QObject::connect(&session, &Session::closed, &closedLoop, [&](Session*) {
        closed = true;
        closedLoop.quit();
    });

    stub.closePeer();
    closedTimer.start(3000);
    if (!closed) {
        closedLoop.exec();
    }
    EXPECT_TRUE(closed);
    EXPECT_FALSE(session.isConnected());

    // 断开后半包缓冲已复位，不再产生帧。
    QTest::qWait(300);
    EXPECT_TRUE(captured.empty());
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_session.moc"
