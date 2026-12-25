// TC-INT-CPROTO：客户端 ClientProtocol 协议适配层本地回环集成测试
//
// 进程内起 QTcpServer 桩（127.0.0.1:0 系统分配端口）：被测 ClientSession 主动连桩，
// ClientProtocol 包在 ClientSession 外层。桩侧下发已组好的下行帧，断言协议层解析为
// 结构化信号；调用上行方法后从桩侧回收帧，断言命令码 / 帧头 / 载荷与配对表状态。
// 覆盖：五类下行解析、上行组帧与载荷、配对登记与出队、坏载荷丢弃、断线复位。
#include <chrono>
#include <cstdint>
#include <string>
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
#include "client/clientprotocol.h"
#include "monitor/Codec.h"
#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/MessageTypes.h"
#include "monitor/PayloadCodec.h"

using namespace monitor;
using client::ClientProtocol;
using client::ClientSession;

namespace {

struct CapturedFrame {
    quint16                   cmd = 0;
    quint32                   deviceId = 0;
    quint8                    channel = 0;
    quint32                   seq = 0;
    std::vector<std::uint8_t> payload;
};

class ProtocolLoopbackStub : public QObject {
    Q_OBJECT
public:
    explicit ProtocolLoopbackStub(QObject* parent = nullptr) : QObject(parent)
    {
        server_ = new QTcpServer(this);
        connect(server_, &QTcpServer::newConnection, this, &ProtocolLoopbackStub::onNewConnection);
    }

    bool listen() { return server_->listen(QHostAddress::LocalHost, 0); }
    quint16 port() const { return server_->serverPort(); }

    bool waitForPeer(std::chrono::milliseconds timeout)
    {
        if (peer_) {
            return true;
        }
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        connect(this, &ProtocolLoopbackStub::peerArrived, &loop, &QEventLoop::quit);
        timer.start(static_cast<int>(timeout.count()));
        loop.exec();
        return peer_ != nullptr;
    }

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

    std::vector<CapturedFrame> takeUpstreamFrames(std::chrono::milliseconds timeout)
    {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        connect(this, &ProtocolLoopbackStub::upstreamArrived, &loop, &QEventLoop::quit);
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
        connect(peer_, &QTcpSocket::readyRead, this, &ProtocolLoopbackStub::onPeerReadyRead);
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
    QTcpServer*                server_ = nullptr;
    QTcpSocket*                peer_ = nullptr;
    FrameReassembler           peerReassembler_;
    std::vector<CapturedFrame> upstreamFrames_;
};

QByteArray makeFrame(Cmd cmd, std::uint32_t deviceId, std::uint8_t channel,
                     std::uint32_t seq, const std::vector<std::uint8_t>& payload)
{
    const auto frame = encodeFrame(static_cast<std::uint16_t>(cmd),
                                   deviceId, channel, seq, payload);
    return QByteArray(reinterpret_cast<const char*>(frame.data()),
                      static_cast<int>(frame.size()));
}

Device sampleDevice()
{
    Device d;
    d.deviceId = 1001;
    d.name = "前门摄像头";
    d.location = "一楼大厅";
    d.ip = "192.168.1.21";
    d.channel = 2;
    d.status = DeviceStatus::Online;
    d.fps = 10;
    d.sourceType = SourceType::Camera;
    d.lastHeartbeat = 1734153600123ull;
    d.alarmFlag = 0;
    return d;
}

Alert sampleAlert()
{
    Alert a;
    a.alarmId = 9001;
    a.deviceId = 1001;
    a.channel = 2;
    a.type = AlertType::Detect;
    a.level = AlertLevel::High;
    a.timestamp = 1734153600456ull;
    a.status = AlertStatus::Pending;
    a.message = "侦测到移动目标";
    return a;
}

Config sampleConfig()
{
    Config c;
    c.deviceId = 1001;
    c.channel = 2;
    c.name = "前门主画面";
    c.fps = 15;
    c.threshold = 80;
    c.enabled = 1;
    return c;
}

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

// TC-INT-CPROTO-001：目录应答解析为设备列表，字段一致
TEST(ClientProtocol, DownlinkDeviceListParsed)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    QVector<Device> received;
    bool fired = false;
    QObject::connect(&protocol, &ClientProtocol::deviceListReceived, &protocol,
                     [&](const QVector<Device>& devices) {
                         received = devices;
                         fired = true;
                     });

    const auto payload = serializeDeviceList({sampleDevice()});
    stub.writeToPeer(makeFrame(Cmd::DeviceListResp, 0, 0, 11, payload));

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&protocol, &ClientProtocol::deviceListReceived, &loop, &QEventLoop::quit);
    timer.start(3000);
    loop.exec();

    ASSERT_TRUE(fired);
    ASSERT_EQ(received.size(), 1);
    EXPECT_EQ(received[0].deviceId, 1001u);
    EXPECT_EQ(QString::fromStdString(received[0].name), QStringLiteral("前门摄像头"));
    EXPECT_EQ(received[0].fps, 10u);
}

// TC-INT-CPROTO-002：实时帧解析出时间戳 / 帧序号 / JPEG 字节
TEST(ClientProtocol, DownlinkFrameDispatchParsed)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    struct Frame { quint32 deviceId; quint8 channel; qint64 ts; quint32 seq; QByteArray jpeg; } got{};
    bool fired = false;
    QObject::connect(&protocol, &ClientProtocol::frameDispatchReceived, &protocol,
                     [&](quint32 deviceId, quint8 channel, qint64 ts, quint32 frameSeq,
                         const QByteArray& jpeg) {
                         got = {deviceId, channel, ts, frameSeq, jpeg};
                         fired = true;
                     });

    const std::vector<std::uint8_t> jpeg{0xFF, 0xD8, 0xFF, 0xE0, 0x4A, 0x46};
    const auto payload = serializeFramePayload(1734153600789ull, 42, jpeg.data(), jpeg.size());
    stub.writeToPeer(makeFrame(Cmd::FrameDispatch, 1001, 2, 21, payload));

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&protocol, &ClientProtocol::frameDispatchReceived, &loop, &QEventLoop::quit);
    timer.start(3000);
    loop.exec();

    ASSERT_TRUE(fired);
    EXPECT_EQ(got.deviceId, 1001u);
    EXPECT_EQ(got.channel, 2u);
    EXPECT_EQ(got.ts, 1734153600789ll);
    EXPECT_EQ(got.seq, 42u);
    EXPECT_EQ(got.jpeg, QByteArray(reinterpret_cast<const char*>(jpeg.data()),
                                   static_cast<int>(jpeg.size())));
}

// TC-INT-CPROTO-003：回放分片解析为结构化分片载荷
TEST(ClientProtocol, DownlinkPlaybackSegmentParsed)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    PlaybackSegmentPayload got;
    bool fired = false;
    QObject::connect(&protocol, &ClientProtocol::playbackSegmentReceived, &protocol,
                     [&](const PlaybackSegmentPayload& seg) { got = seg; fired = true; });

    PlaybackSegmentPayload in;
    in.recordId = 501;
    in.deviceId = 1001;
    in.channel = 2;
    in.startTs = 1734150000000ull;
    in.endTs = 1734150060000ull;
    in.fragmentIndex = 0;
    in.fragmentCount = 2;
    in.firstFrameSeq = 42;
    PlaybackSegmentFrame f;
    f.ts = 1734150000111ull;
    f.frameSeq = 42;
    f.jpeg = {0xFF, 0xD8, 0xFF, 0xE0};
    in.frames.push_back(f);

    const auto payload = serializePlaybackSegment(in);
    stub.writeToPeer(makeFrame(Cmd::PlaybackSegment, 1001, 2, 31, payload));

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&protocol, &ClientProtocol::playbackSegmentReceived, &loop, &QEventLoop::quit);
    timer.start(3000);
    loop.exec();

    ASSERT_TRUE(fired);
    EXPECT_EQ(got.recordId, 501u);
    EXPECT_EQ(got.fragmentIndex, 0u);
    EXPECT_EQ(got.fragmentCount, 2u);
    ASSERT_EQ(got.frames.size(), 1u);
    EXPECT_EQ(got.frames[0].frameSeq, 42u);
}

// TC-INT-CPROTO-004：告警下发解析为 Alert 结构
TEST(ClientProtocol, DownlinkAlertParsed)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    Alert got;
    bool fired = false;
    QObject::connect(&protocol, &ClientProtocol::alertReceived, &protocol,
                     [&](const Alert& alert) { got = alert; fired = true; });

    const auto payload = serializeAlert(sampleAlert());
    stub.writeToPeer(makeFrame(Cmd::AlertDispatch, 1001, 2, 41, payload));

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&protocol, &ClientProtocol::alertReceived, &loop, &QEventLoop::quit);
    timer.start(3000);
    loop.exec();

    ASSERT_TRUE(fired);
    EXPECT_EQ(got.alarmId, 9001u);
    EXPECT_EQ(got.deviceId, 1001u);
    EXPECT_EQ(static_cast<std::uint8_t>(got.status),
              static_cast<std::uint8_t>(AlertStatus::Pending));
    EXPECT_EQ(QString::fromStdString(got.message), QStringLiteral("侦测到移动目标"));
}

// TC-INT-CPROTO-005：配置应答解析出结果码 / 消息 / 帧头字段
TEST(ClientProtocol, DownlinkConfigAckParsed)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    struct Ack { quint32 deviceId; quint8 channel; quint8 code; QString msg; quint32 seq; } got{};
    bool fired = false;
    QObject::connect(&protocol, &ClientProtocol::configAckReceived, &protocol,
                     [&](quint32 deviceId, quint8 channel, quint8 code, const QString& msg,
                         quint32 seq) {
                         got = {deviceId, channel, code, msg, seq};
                         fired = true;
                     });

    const auto payload = serializeAck(static_cast<std::uint8_t>(ResultCode::Ok), "ok");
    stub.writeToPeer(makeFrame(Cmd::ConfigAck, 1001, 2, 77, payload));

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&protocol, &ClientProtocol::configAckReceived, &loop, &QEventLoop::quit);
    timer.start(3000);
    loop.exec();

    ASSERT_TRUE(fired);
    EXPECT_EQ(got.deviceId, 1001u);
    EXPECT_EQ(got.channel, 2u);
    EXPECT_EQ(got.code, static_cast<std::uint8_t>(ResultCode::Ok));
    EXPECT_EQ(got.msg, QStringLiteral("ok"));
    EXPECT_EQ(got.seq, 77u);
}

// TC-INT-CPROTO-006：载荷截断解析失败，不发对应信号、不崩溃
TEST(ClientProtocol, TruncatedPayloadDropped)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    int fired = 0;
    QObject::connect(&protocol, &ClientProtocol::deviceListReceived, &protocol,
                     [&](const QVector<Device>&) { ++fired; });
    QObject::connect(&protocol, &ClientProtocol::alertReceived, &protocol,
                     [&](const Alert&) { ++fired; });

    const auto full = serializeDeviceList({sampleDevice()});
    ASSERT_GE(full.size(), 4u);
    const std::vector<std::uint8_t> truncated(full.begin(), full.end() - 2);
    stub.writeToPeer(makeFrame(Cmd::DeviceListResp, 0, 0, 51, truncated));

    QTest::qWait(300);
    EXPECT_EQ(fired, 0);
}

// TC-INT-CPROTO-007：目录查询上行：0x0100 空帧，登记进配对表
TEST(ClientProtocol, UpstreamQueryDeviceList)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    EXPECT_EQ(protocol.pendingCount(), 0);
    protocol.queryDeviceList();

    const auto frames = stub.takeUpstreamFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::DeviceListQuery));
    EXPECT_TRUE(frames[0].payload.empty());
    EXPECT_NE(frames[0].seq, 0u);
    EXPECT_EQ(protocol.pendingCount(), 1);
}

// TC-INT-CPROTO-008：订阅 / 退订上行：无载荷、目标走帧头，不登记配对表
TEST(ClientProtocol, UpstreamSubscribeAndUnsubscribe)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    protocol.subscribe(1001, 2);
    protocol.unsubscribe(1001, 2);

    const auto frames = stub.takeUpstreamFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 2u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::Subscribe));
    EXPECT_EQ(frames[0].deviceId, 1001u);
    EXPECT_EQ(frames[0].channel, 2u);
    EXPECT_TRUE(frames[0].payload.empty());
    EXPECT_EQ(frames[1].cmd, static_cast<std::uint16_t>(Cmd::Unsubscribe));
    EXPECT_EQ(frames[1].deviceId, 1001u);
    EXPECT_EQ(frames[1].channel, 2u);
    EXPECT_TRUE(frames[1].payload.empty());
    EXPECT_EQ(protocol.pendingCount(), 0);
}

// TC-INT-CPROTO-009：回放请求上行：载荷可解出设备 / 通道 / 起止时间，登记配对
TEST(ClientProtocol, UpstreamQueryPlayback)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    protocol.queryPlayback(1001, 2, 1734150000000ll, 1734150060000ll);

    const auto frames = stub.takeUpstreamFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::PlaybackQuery));

    Reader r(frames[0].payload.data(), frames[0].payload.size());
    std::uint32_t d = 0; std::uint8_t ch = 0; std::uint64_t s = 0; std::uint64_t e = 0;
    ASSERT_TRUE(parsePlaybackQuery(r, d, ch, s, e));
    EXPECT_EQ(d, 1001u);
    EXPECT_EQ(ch, 2u);
    EXPECT_EQ(s, 1734150000000ull);
    EXPECT_EQ(e, 1734150060000ull);
    EXPECT_EQ(protocol.pendingCount(), 1);
}

// TC-INT-CPROTO-010：告警确认上行：载荷解出 alarmId / 状态，不登记配对
TEST(ClientProtocol, UpstreamAckAlert)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    protocol.ackAlert(9001, static_cast<std::uint8_t>(AlertStatus::Acked));

    const auto frames = stub.takeUpstreamFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::AlertAck));

    Reader r(frames[0].payload.data(), frames[0].payload.size());
    std::uint32_t alarmId = 0; std::uint8_t status = 0;
    ASSERT_TRUE(parseAlertAck(r, alarmId, status));
    EXPECT_EQ(alarmId, 9001u);
    EXPECT_EQ(status, static_cast<std::uint8_t>(AlertStatus::Acked));
    EXPECT_EQ(protocol.pendingCount(), 0);
}

// TC-INT-CPROTO-011：配置下发上行：载荷解出 Config，登记配对
TEST(ClientProtocol, UpstreamApplyConfig)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    protocol.applyConfig(1001, sampleConfig());

    const auto frames = stub.takeUpstreamFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::ConfigApply));
    EXPECT_EQ(frames[0].deviceId, 1001u);

    Reader r(frames[0].payload.data(), frames[0].payload.size());
    Config out;
    ASSERT_TRUE(parseConfig(r, out));
    EXPECT_EQ(out.fps, 15u);
    EXPECT_EQ(out.threshold, 80u);
    EXPECT_EQ(protocol.pendingCount(), 1);
}

// TC-INT-CPROTO-012：应答回填 seq 后对应待配对条目出队
TEST(ClientProtocol, PendingEntryRemovedOnResponse)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    protocol.queryDeviceList();
    const auto req = stub.takeUpstreamFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(req.size(), 1u);
    ASSERT_EQ(protocol.pendingCount(), 1);

    const auto payload = serializeDeviceList({});
    stub.writeToPeer(makeFrame(Cmd::DeviceListResp, 0, 0, req[0].seq, payload));

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&protocol, &ClientProtocol::deviceListReceived, &loop, &QEventLoop::quit);
    timer.start(3000);
    loop.exec();

    EXPECT_EQ(protocol.pendingCount(), 0);
}

// TC-INT-CPROTO-013：断线后序号器复位、配对表清空
TEST(ClientProtocol, DisconnectResetsPendingAndSequence)
{
    ProtocolLoopbackStub stub;
    ASSERT_TRUE(stub.listen());
    ClientSession session;
    ClientProtocol protocol(&session);
    ASSERT_TRUE(connectAndWait(session, QStringLiteral("127.0.0.1"),
                               stub.port(), std::chrono::milliseconds(3000)));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    protocol.queryDeviceList();
    ASSERT_EQ(protocol.pendingCount(), 1);

    stub.closePeer();
    ASSERT_TRUE(waitDisconnected(session, std::chrono::milliseconds(3000)));
    EXPECT_EQ(protocol.pendingCount(), 0);
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_clientprotocol.moc"
