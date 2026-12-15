// TC-INT：DeviceSession 装配闭环集成测试
//
// 进程内起 QTcpServer 桩（127.0.0.1:0），桩侧 FrameReassembler 拆包缓存完整帧，
// 按用例回注册应答。覆盖：注册成功进入采集态、采集上行帧可被收到并反解、
// 断连停采、注册拒绝不上行。Reporter 内部组帧/拆包/应答配对不在本批重复覆盖。
#include <chrono>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>
#include <QGuiApplication>
#include <QBuffer>
#include <QEventLoop>
#include <QHostAddress>
#include <QImageReader>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include "device_simulator/device_session.h"
#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/PayloadCodec.h"
#include "monitor/ProtocolConfig.h"
#include "monitor/ProtocolDefs.h"

using namespace monitor;
using devsim::DeviceSession;
using devsim::SessionConfig;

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

Device makeDevice()
{
    Device d;
    d.deviceId   = 3001;
    d.name       = "测试设备";
    d.location   = "本机回环";
    d.ip         = "127.0.0.1";
    d.channel    = 1;
    d.status     = DeviceStatus::Online;
    d.fps        = 15;
    d.sourceType = SourceType::Virtual;
    d.lastHeartbeat = 0;
    d.alarmFlag  = 0;
    return d;
}

SessionConfig makeConfig(LoopbackStub& stub)
{
    SessionConfig cfg;
    cfg.host = QStringLiteral("127.0.0.1");
    cfg.port = stub.port();
    cfg.device = makeDevice();
    cfg.jpegQuality = 75;
    return cfg;
}

// 启动会话并完成注册，使采集定时器进入采集态。
void bringUpOnline(LoopbackStub& stub, DeviceSession& session)
{
    QSignalSpy onlineSpy(&session, &DeviceSession::online);
    session.start();
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    const auto reg = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(reg.size(), 1u);
    stub.sendRegisterAck(session.device().deviceId,
                         static_cast<std::uint8_t>(ResultCode::Ok));
    ASSERT_TRUE(onlineSpy.wait(3000));
}

} // namespace

// TC-INT-DS-001：注册成功后进入采集态
TEST(DeviceSession, OnlineAfterRegisterOk)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    DeviceSession session(makeConfig(stub));
    bringUpOnline(stub, session);

    EXPECT_TRUE(session.isStreaming());
    ASSERT_NE(session.source(), nullptr);
    EXPECT_EQ(session.source()->type(), SourceType::Virtual);
}

// TC-INT-DS-002：采集上行帧可被桩收到，载荷可解析、JPEG 可反解
TEST(DeviceSession, FrameUploadedAndDecodable)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    DeviceSession session(makeConfig(stub));
    bringUpOnline(stub, session);

    const auto frames = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_FALSE(frames.empty());

    const auto it = std::find_if(frames.begin(), frames.end(), [](const DecodedFrame& f) {
        return f.cmd == static_cast<std::uint16_t>(Cmd::FrameReport);
    });
    ASSERT_NE(it, frames.end()) << "桩侧未收到 FrameReport 帧";

    EXPECT_EQ(it->deviceId, session.device().deviceId);
    EXPECT_EQ(it->channel, session.device().channel);

    Reader reader(it->payload.data(), it->payload.size());
    std::uint64_t ts = 0;
    std::uint32_t frameSeq = 0;
    std::vector<std::uint8_t> jpeg;
    ASSERT_TRUE(parseFramePayload(reader, ts, frameSeq, jpeg));
    EXPECT_EQ(frameSeq, 1u);
    EXPECT_FALSE(jpeg.empty());

    QByteArray bytes(reinterpret_cast<const char*>(jpeg.data()),
                     static_cast<int>(jpeg.size()));
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader imageReader(&buffer);
    const QImage image = imageReader.read();
    EXPECT_FALSE(image.isNull());
    EXPECT_EQ(image.width(), 320);
    EXPECT_EQ(image.height(), 240);
}

// TC-INT-DS-003：断连后停止采集，窗口内不再收到新帧
TEST(DeviceSession, StopsCaptureAfterDisconnect)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    DeviceSession session(makeConfig(stub));
    session.reporter().setAutoReconnect(false);
    bringUpOnline(stub, session);

    QSignalSpy offlineSpy(&session, &DeviceSession::offline);
    stub.closePeer();
    ASSERT_TRUE(offlineSpy.wait(3000));
    EXPECT_FALSE(session.isStreaming());

    // 等一个采集周期以上，取桩侧缓存，不应再有新的 FrameReport。
    const auto rest = stub.takeFrames(std::chrono::milliseconds(150));
    const bool hasReport = std::any_of(rest.begin(), rest.end(), [](const DecodedFrame& f) {
        return f.cmd == static_cast<std::uint16_t>(Cmd::FrameReport);
    });
    EXPECT_FALSE(hasReport);
}

// TC-INT-DS-004：注册被拒不上行帧
TEST(DeviceSession, NoUploadWhenRegisterRejected)
{
    LoopbackStub stub;
    ASSERT_TRUE(stub.listen());

    DeviceSession session(makeConfig(stub));
    session.reporter().setAutoReconnect(false); // 拒绝用例不自动重连，避免干扰断言

    QSignalSpy failSpy(&session, &DeviceSession::registerFailed);
    session.start();
    ASSERT_TRUE(stub.waitForPeer(std::chrono::milliseconds(3000)));

    const auto reg = stub.takeFrames(std::chrono::milliseconds(3000));
    ASSERT_EQ(reg.size(), 1u);
    stub.sendRegisterAck(session.device().deviceId,
                         static_cast<std::uint8_t>(ResultCode::BadParam));
    ASSERT_TRUE(failSpy.wait(3000));

    EXPECT_FALSE(session.isStreaming());
    const auto rest = stub.takeFrames(std::chrono::milliseconds(150));
    const bool hasReport = std::any_of(rest.begin(), rest.end(), [](const DecodedFrame& f) {
        return f.cmd == static_cast<std::uint16_t>(Cmd::FrameReport);
    });
    EXPECT_FALSE(hasReport);
}

// 虚拟源 QPainter 需要 Gui 应用实例；离屏平台运行，不弹窗。
int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_device_session.moc"
