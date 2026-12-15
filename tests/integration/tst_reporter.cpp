// TC-INT：Reporter 本地回环集成测试
//
// 进程内起一个 QTcpServer 桩（监听 127.0.0.1:0，系统分配端口），桩侧用
// FrameReassembler 拆包并缓存完整帧，按用例回注册应答；Reporter 与桩经回环
// socket 通信。覆盖：连接建立、注册成功/拒绝往返、帧头/载荷字段、周期心跳、
// 断线半包复位重连、帧/片段/告警上行组帧与未注册门禁。CmdPush 下行解析与
// 告警 ACK 回包留后续批次。
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>
#include <QCoreApplication>
#include <QEventLoop>
#include <QHostAddress>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include "device_simulator/reporter.h"
#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/PayloadCodec.h"
#include "monitor/ProtocolConfig.h"
#include "monitor/ProtocolDefs.h"

using namespace monitor;
using devsim::Reporter;

namespace {

// 本地回环桩对端：拆包缓存上行帧，按需回注册应答。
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
    bool hasPeer() const { return peer_ != nullptr; }

    // 等桩侧 accept 完成（peer_ 就绪）；peer 已存在则立即返回。
    // Reporter 侧 connected 与桩侧 newConnection 是两侧各自派发的异步事件，
    // 先后顺序不保证，不能靠 Reporter 信号顺带等待桩侧连接。
    bool waitForPeer(std::chrono::milliseconds timeout)
    {
        if (peer_) {
            return true;
        }
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        connect(this, &LoopbackStub::peerArrived, &loop, &QEventLoop::quit);
        timer.start(static_cast<int>(timeout.count()));
        loop.exec();
        return peer_ != nullptr;
    }

    // 取走缓存帧；缓冲为空时阻塞到首帧到达或超时，返回当前缓存拷贝并清空。
    std::vector<DecodedFrame> takeFrames(std::chrono::milliseconds timeout)
    {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        connect(this, &LoopbackStub::frameArrived, &loop, &QEventLoop::quit);
        timer.start(static_cast<int>(timeout.count()));
        if (frames_.empty()) {
            loop.exec();
        }
        auto out = std::move(frames_);
        frames_.clear();
        return out;
    }

    void sendRegisterAck(quint32 deviceId, std::uint8_t resultCode)
    {
        if (!peer_) {
            return;
        }
        const auto payload = serializeRegisterAck(deviceId, resultCode);
        const auto frame = encodeFrame(static_cast<std::uint16_t>(Cmd::RegisterAck),
                                       deviceId, 0, lastReqSeq_, payload);
        peer_->write(reinterpret_cast<const char*>(frame.data()),
                     static_cast<qint64>(frame.size()));
        peer_->flush();
    }

    // 回一条 ACK 帧（0x0020）：seq 回填对端请求序号；用于指令 ACK 与告警应答配对。
    void sendCmdAck(quint32 reqSeq, std::uint8_t resultCode, quint32 deviceId = 0)
    {
        if (!peer_) {
            return;
        }
        const auto payload = serializeAck(resultCode, "");
        const auto frame = encodeFrame(static_cast<std::uint16_t>(Cmd::CmdAck),
                                       deviceId, 0, reqSeq, payload);
        peer_->write(reinterpret_cast<const char*>(frame.data()),
                     static_cast<qint64>(frame.size()));
        peer_->flush();
    }

    // 原样写入一段字节（用于注入半包残帧 / 下行 CmdPush 帧），不经拆包缓存。
    void writeRaw(const QByteArray& bytes)
    {
        if (!peer_ || bytes.isEmpty()) {
            return;
        }
        peer_->write(bytes);
        peer_->flush();
    }

    // 断开当前对端连接并清空引用；服务端继续监听，等待下一次接入。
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
        connect(peer_, &QTcpSocket::readyRead, this, &LoopbackStub::onReadyRead);
        emit peerArrived();
    }

    void onReadyRead()
    {
        const QByteArray data = peer_->readAll();
        if (data.isEmpty()) {
            return;
        }
        reassembler_.feed(reinterpret_cast<const std::uint8_t*>(data.constData()),
                          static_cast<std::size_t>(data.size()));
        DecodedFrame frame;
        while (reassembler_.pollFrame(frame)) {
            lastReqSeq_ = frame.seq;
            frames_.push_back(frame);
        }
        emit frameArrived();
    }

signals:
    void frameArrived();
    void peerArrived();

private:
    QTcpServer*               server_ = nullptr;
    QTcpSocket*               peer_ = nullptr;
    FrameReassembler          reassembler_;
    std::vector<DecodedFrame> frames_;
    std::uint32_t             lastReqSeq_ = SEQ_INVALID;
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

Record makeRecord()
{
    Record r;
    r.recordId = 7;
    r.deviceId = 2001;
    r.channel = 3;
    r.startTs = 1734153600000ull;
    r.endTs = 1734153660000ull;
    r.filePath = "seg_7.mp4";
    r.frameCount = 30;
    return r;
}

Alert makeAlert()
{
    Alert a;
    a.alarmId = 9;
    a.deviceId = 2001;
    a.channel = 3;
    a.type = AlertType::Detect;
    a.level = AlertLevel::High;
    a.timestamp = 1734153600999ull;
    a.status = AlertStatus::Pending;
    a.message = "越限告警";
    return a;
}

Config makeConfig()
{
    Config c;
    c.deviceId = 2001;
    c.channel = 3;
    c.name = "前门通道";
    c.fps = 20;
    c.threshold = 80;
    c.enabled = 1;
    return c;
}

// 连接桩并完成注册，使 Reporter 进入 Registered 态。
void connectAndRegister(LoopbackStub& stub, Reporter& reporter, const Device& d)
{
    QSignalSpy connSpy(&reporter, &Reporter::platformConnected);
    reporter.connectTo(QStringLiteral("127.0.0.1"), stub.port());
    ASSERT_TRUE(connSpy.wait(3000));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    reporter.registerDevice(d);
    const auto reg = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(reg.size(), 1u);
    stub.sendRegisterAck(d.deviceId, static_cast<std::uint8_t>(ResultCode::Ok));
    QSignalSpy regSpy(&reporter, &Reporter::registered);
    ASSERT_TRUE(regSpy.wait(3000));
}

} // namespace

// TC-INT-RP-001：本地回环连接建立
TEST(Reporter, ConnectToLocalLoopback)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    QSignalSpy connSpy(&reporter, &Reporter::platformConnected);
    reporter.connectTo(QStringLiteral("127.0.0.1"), stub.port());

    ASSERT_TRUE(connSpy.wait(3000));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));
    EXPECT_TRUE(stub.hasPeer());
}

// TC-INT-RP-002：注册成功往返
TEST(Reporter, RegisterSuccessRoundTrip)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    QSignalSpy connSpy(&reporter, &Reporter::platformConnected);
    reporter.connectTo(QStringLiteral("127.0.0.1"), stub.port());
    ASSERT_TRUE(connSpy.wait(3000));

    const Device d = makeDevice(2001, 3, 15);
    reporter.registerDevice(d);

    auto frames = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::DeviceRegister));

    stub.sendRegisterAck(2001, static_cast<std::uint8_t>(ResultCode::Ok));

    QSignalSpy regSpy(&reporter, &Reporter::registered);
    ASSERT_TRUE(regSpy.wait(3000));
    const auto args = regSpy.takeFirst();
    EXPECT_EQ(args.at(0).toUInt(), 2001u);
    EXPECT_EQ(args.at(1).toUInt(), static_cast<std::uint64_t>(ResultCode::Ok));
}

// TC-INT-RP-003：注册被拒不启心跳
TEST(Reporter, RegisterRejectedNoHeartbeat)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    QSignalSpy connSpy(&reporter, &Reporter::platformConnected);
    reporter.connectTo(QStringLiteral("127.0.0.1"), stub.port());
    ASSERT_TRUE(connSpy.wait(3000));

    const Device d = makeDevice(2002, 1, 10);
    reporter.registerDevice(d);
    const auto regFrames = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(regFrames.size(), 1u);

    stub.sendRegisterAck(2002, static_cast<std::uint8_t>(ResultCode::NoDevice));

    QSignalSpy regSpy(&reporter, &Reporter::registered);
    ASSERT_TRUE(regSpy.wait(3000));
    const auto args = regSpy.takeFirst();
    EXPECT_EQ(args.at(1).toUInt(), static_cast<std::uint64_t>(ResultCode::NoDevice));

    // 被拒后不进入 Registered：短窗口内桩侧不应收到心跳帧。
    const auto later = stub.takeFrames(std::chrono::milliseconds(1200));
    EXPECT_TRUE(later.empty());
}

// TC-INT-RP-004：注册帧帧头与载荷字段正确
TEST(Reporter, RegisterFrameHeaderAndPayloadMatch)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    QSignalSpy connSpy(&reporter, &Reporter::platformConnected);
    reporter.connectTo(QStringLiteral("127.0.0.1"), stub.port());
    ASSERT_TRUE(connSpy.wait(3000));

    const Device d = makeDevice(2001, 3, 15);
    reporter.registerDevice(d);

    const auto frames = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    const auto& frame = frames[0];

    EXPECT_EQ(frame.deviceId, 2001u);
    EXPECT_EQ(frame.channel, 3u);
    EXPECT_GE(frame.seq, 1u); // 序号从 1 起，跳过 0

    Reader reader(frame.payload.data(), frame.payload.size());
    Device out;
    ASSERT_TRUE(parseDevice(reader, out));
    EXPECT_EQ(out.name, d.name);
    EXPECT_EQ(out.fps, d.fps);
    EXPECT_EQ(out.sourceType, d.sourceType);
}

// TC-INT-RP-005：注册成功后周期心跳到达
TEST(Reporter, HeartbeatArrivesAfterRegistered)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    QSignalSpy connSpy(&reporter, &Reporter::platformConnected);
    reporter.connectTo(QStringLiteral("127.0.0.1"), stub.port());
    ASSERT_TRUE(connSpy.wait(3000));

    const Device d = makeDevice(2001, 3, 15);
    reporter.registerDevice(d);
    const auto regFrames = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(regFrames.size(), 1u);

    stub.sendRegisterAck(2001, static_cast<std::uint8_t>(ResultCode::Ok));
    QSignalSpy regSpy(&reporter, &Reporter::registered);
    ASSERT_TRUE(regSpy.wait(3000));

    const auto hbFrames = stub.takeFrames(std::chrono::milliseconds(6000));
    ASSERT_FALSE(hbFrames.empty());

    const auto hbIt = std::find_if(hbFrames.begin(), hbFrames.end(),
                                   [](const DecodedFrame& f) {
                                       return f.cmd == static_cast<std::uint16_t>(Cmd::Heartbeat);
                                   });
    ASSERT_NE(hbIt, hbFrames.end());
    EXPECT_EQ(hbIt->deviceId, 2001u);

    Reader reader(hbIt->payload.data(), hbIt->payload.size());
    Device out;
    ASSERT_TRUE(parseHeartbeat(reader, out));
    EXPECT_EQ(out.fps, d.fps);
}

// TC-INT-RP-006：断线复位后重连，旧半包残帧不污染新连接解析
TEST(Reporter, ReconnectAfterDropClearsStaleHalfFrame)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    QSignalSpy connSpy(&reporter, &Reporter::platformConnected);
    reporter.connectTo(QStringLiteral("127.0.0.1"), stub.port());
    ASSERT_TRUE(connSpy.wait(3000));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    // 第一次连接：注册成功。
    const Device d = makeDevice(2001, 3, 15);
    reporter.registerDevice(d);
    const auto regFirst = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(regFirst.size(), 1u);
    stub.sendRegisterAck(2001, static_cast<std::uint8_t>(ResultCode::Ok));
    QSignalSpy regSpy(&reporter, &Reporter::registered);
    ASSERT_TRUE(regSpy.wait(3000));
    EXPECT_EQ(regSpy.takeFirst().at(1).toUInt(),
              static_cast<std::uint64_t>(ResultCode::Ok));

    // 往Reporter方向注入一帧的前 10 字节（半包），随后断开连接。
    const auto regPayload = serializeDevice(d);
    const auto full = encodeFrame(static_cast<std::uint16_t>(Cmd::DeviceRegister),
                                  d.deviceId, d.channel, 2, regPayload);
    const QByteArray half(reinterpret_cast<const char*>(full.data()), 10);
    stub.writeRaw(half);

    QSignalSpy discSpy(&reporter, &Reporter::platformDisconnected);
    stub.closePeer();
    ASSERT_TRUE(discSpy.wait(3000));

    // 重新连接：onConnected 用缓存设备自动重注册。
    QSignalSpy connSpy2(&reporter, &Reporter::platformConnected);
    reporter.connectTo(QStringLiteral("127.0.0.1"), stub.port());
    ASSERT_TRUE(connSpy2.wait(3000));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    const auto regSecond = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_FALSE(regSecond.empty());
    EXPECT_EQ(regSecond[0].cmd, static_cast<std::uint16_t>(Cmd::DeviceRegister));
    EXPECT_EQ(regSecond[0].deviceId, 2001u);

    stub.sendRegisterAck(2001, static_cast<std::uint8_t>(ResultCode::Ok));
    QSignalSpy regSpy2(&reporter, &Reporter::registered);
    ASSERT_TRUE(regSpy2.wait(3000));
    EXPECT_EQ(regSpy2.takeFirst().at(1).toUInt(),
              static_cast<std::uint64_t>(ResultCode::Ok));
}

// TC-INT-RP-007：帧上报组帧与载荷往返一致
TEST(Reporter, FrameReportUpstream)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    const Device d = makeDevice(2001, 3, 15);
    connectAndRegister(stub, reporter, d);

    const QByteArray jpeg(64, char(0xAB));
    const qint64 ts = 1734153600123;
    reporter.sendFrame(2001, 3, jpeg, ts, 42);

    const auto frames = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::FrameReport));
    EXPECT_EQ(frames[0].deviceId, 2001u);
    EXPECT_EQ(frames[0].channel, 3u);

    Reader reader(frames[0].payload.data(), frames[0].payload.size());
    std::uint64_t outTs = 0;
    std::uint32_t outFrameSeq = 0;
    std::vector<std::uint8_t> outData;
    ASSERT_TRUE(parseFramePayload(reader, outTs, outFrameSeq, outData));
    EXPECT_EQ(outTs, static_cast<std::uint64_t>(ts));
    EXPECT_EQ(outFrameSeq, 42u);
    ASSERT_EQ(outData.size(), 64u);
    EXPECT_TRUE(std::all_of(outData.begin(), outData.end(),
                            [](std::uint8_t b) { return b == 0xAB; }));
}

// TC-INT-RP-008：片段索引上报组帧与载荷往返一致
TEST(Reporter, SegmentReportUpstream)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    const Device d = makeDevice(2001, 3, 15);
    connectAndRegister(stub, reporter, d);

    const Record rec = makeRecord();
    reporter.sendSegment(2001, 3, rec);

    const auto frames = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::SegmentReport));
    EXPECT_EQ(frames[0].deviceId, 2001u);
    EXPECT_EQ(frames[0].channel, 3u);

    Reader reader(frames[0].payload.data(), frames[0].payload.size());
    Record out;
    ASSERT_TRUE(parseRecord(reader, out));
    EXPECT_EQ(out.recordId, rec.recordId);
    EXPECT_EQ(out.deviceId, rec.deviceId);
    EXPECT_EQ(out.channel, rec.channel);
    EXPECT_EQ(out.startTs, rec.startTs);
    EXPECT_EQ(out.endTs, rec.endTs);
    EXPECT_EQ(out.filePath, rec.filePath);
    EXPECT_EQ(out.frameCount, rec.frameCount);
}

// TC-INT-RP-009：告警上报组帧与载荷往返一致
TEST(Reporter, AlertReportUpstream)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    const Device d = makeDevice(2001, 3, 15);
    connectAndRegister(stub, reporter, d);

    const Alert alert = makeAlert();
    reporter.sendAlert(alert);

    const auto frames = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::AlertReport));
    EXPECT_EQ(frames[0].deviceId, 2001u);
    EXPECT_EQ(frames[0].channel, 3u);

    Reader reader(frames[0].payload.data(), frames[0].payload.size());
    Alert out;
    ASSERT_TRUE(parseAlert(reader, out));
    EXPECT_EQ(out.alarmId, alert.alarmId);
    EXPECT_EQ(out.deviceId, alert.deviceId);
    EXPECT_EQ(out.channel, alert.channel);
    EXPECT_EQ(out.type, alert.type);
    EXPECT_EQ(out.level, alert.level);
    EXPECT_EQ(out.timestamp, alert.timestamp);
    EXPECT_EQ(out.status, alert.status);
    EXPECT_EQ(out.message, alert.message);
}

// TC-INT-RP-010：未注册态上行被门禁拦截，不发出任何帧
TEST(Reporter, UpstreamBlockedBeforeRegistered)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    QSignalSpy connSpy(&reporter, &Reporter::platformConnected);
    reporter.connectTo(QStringLiteral("127.0.0.1"), stub.port());
    ASSERT_TRUE(connSpy.wait(3000));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    // 不注册、不收 Ack：处于 Connected 态，三类上行都应被门禁拦下。
    const QByteArray jpeg(16, char(0x11));
    reporter.sendFrame(2001, 3, jpeg, 1734153600123, 1);
    reporter.sendSegment(2001, 3, makeRecord());
    reporter.sendAlert(makeAlert());

    const auto frames = stub.takeFrames(std::chrono::milliseconds(1200));
    EXPECT_TRUE(frames.empty());
}

// TC-INT-RP-011：CmdPush 下行解析分发，并回 CmdAck（seq 回填）
TEST(Reporter, CmdPushDispatchesConfigAndAcks)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    const Device d = makeDevice(2001, 3, 15);
    connectAndRegister(stub, reporter, d);

    QSignalSpy cfgSpy(&reporter, &Reporter::configReceived);
    QSignalSpy cmdSpy(&reporter, &Reporter::commandReceived);

    const Config cfg = makeConfig();
    const auto payload = serializeConfig(cfg);
    const auto frame = encodeFrame(static_cast<std::uint16_t>(Cmd::CmdPush),
                                   cfg.deviceId, cfg.channel, 7, payload);
    stub.writeRaw(QByteArray(reinterpret_cast<const char*>(frame.data()),
                             static_cast<int>(frame.size())));

    ASSERT_TRUE(cfgSpy.wait(3000));
    ASSERT_EQ(cmdSpy.count(), 1);
    const auto cmdArgs = cmdSpy.takeFirst();
    EXPECT_EQ(cmdArgs.at(0).toUInt(), 7u); // 回填原指令 seq
    EXPECT_EQ(cmdArgs.at(1).toUInt(), 0u); // cmdType 占位

    const auto ackFrames = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_FALSE(ackFrames.empty());
    const auto& ack = ackFrames.back();
    EXPECT_EQ(ack.cmd, static_cast<std::uint16_t>(Cmd::CmdAck));
    EXPECT_EQ(ack.seq, 7u);

    Reader ackReader(ack.payload.data(), ack.payload.size());
    std::uint8_t resultCode = 0;
    std::string  ackMsg;
    ASSERT_TRUE(parseAck(ackReader, resultCode, ackMsg));
    EXPECT_EQ(resultCode, static_cast<std::uint8_t>(ResultCode::Ok));
}

// TC-INT-RP-012：CmdPush 载荷非法，回 BadParam ACK，不下发配置信号
TEST(Reporter, CmdPushBadPayloadReturnsBadParam)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    const Device d = makeDevice(2001, 3, 15);
    connectAndRegister(stub, reporter, d);

    QSignalSpy cfgSpy(&reporter, &Reporter::configReceived);

    const std::vector<std::uint8_t> badPayload{0x01}; // 不足以解析出完整 Config
    const auto frame = encodeFrame(static_cast<std::uint16_t>(Cmd::CmdPush),
                                  2001, 3, 9, badPayload);
    stub.writeRaw(QByteArray(reinterpret_cast<const char*>(frame.data()),
                             static_cast<int>(frame.size())));

    const auto ackFrames = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_FALSE(ackFrames.empty());
    const auto& ack = ackFrames.back();
    EXPECT_EQ(ack.cmd, static_cast<std::uint16_t>(Cmd::CmdAck));
    EXPECT_EQ(ack.seq, 9u);

    Reader ackReader(ack.payload.data(), ack.payload.size());
    std::uint8_t resultCode = 0;
    std::string  ackMsg;
    ASSERT_TRUE(parseAck(ackReader, resultCode, ackMsg));
    EXPECT_EQ(resultCode, static_cast<std::uint8_t>(ResultCode::BadParam));

    EXPECT_EQ(cfgSpy.count(), 0);
}

// TC-INT-RP-013：告警上报收到平台 ACK，按 seq 配对出队并触发 alertSent
TEST(Reporter, AlertAckMatchesAndEmitsSent)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    const Device d = makeDevice(2001, 3, 15);
    connectAndRegister(stub, reporter, d);

    QSignalSpy alertSpy(&reporter, &Reporter::alertSent);

    const Alert a = makeAlert();
    reporter.sendAlert(a);

    const auto frames = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].cmd, static_cast<std::uint16_t>(Cmd::AlertReport));
    const quint32 reqSeq = frames[0].seq;

    stub.sendCmdAck(reqSeq, static_cast<std::uint8_t>(ResultCode::Ok), 2001);
    ASSERT_TRUE(alertSpy.wait(3000));
    const auto args = alertSpy.takeFirst();
    EXPECT_EQ(args.at(0).toUInt(), a.alarmId);
    EXPECT_TRUE(args.at(1).toBool());
}

// TC-INT-RP-014：未注册期间告警缓存入队，注册成功后补发
TEST(Reporter, AlertBufferedOfflineThenFlushedAfterRegister)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    Reporter reporter;
    QSignalSpy connSpy(&reporter, &Reporter::platformConnected);
    reporter.connectTo(QStringLiteral("127.0.0.1"), stub.port());
    ASSERT_TRUE(connSpy.wait(3000));
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    // Connected 未注册：告警入待补发队列，桩侧不应收到。
    reporter.sendAlert(makeAlert());
    const auto early = stub.takeFrames(std::chrono::milliseconds(1200));
    EXPECT_TRUE(early.empty());

    // 完成注册成功，flushPendingAlerts 补发缓存告警。
    const Device d = makeDevice(2001, 3, 15);
    reporter.registerDevice(d);
    const auto reg = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(reg.size(), 1u);
    stub.sendRegisterAck(2001, static_cast<std::uint8_t>(ResultCode::Ok));
    QSignalSpy regSpy(&reporter, &Reporter::registered);
    ASSERT_TRUE(regSpy.wait(3000));

    const auto flushed = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_FALSE(flushed.empty());
    const auto it = std::find_if(flushed.begin(), flushed.end(),
                                 [](const DecodedFrame& f) {
                                     return f.cmd == static_cast<std::uint16_t>(Cmd::AlertReport);
                                 });
    ASSERT_NE(it, flushed.end());
    EXPECT_EQ(it->deviceId, 2001u);
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_reporter.moc"
