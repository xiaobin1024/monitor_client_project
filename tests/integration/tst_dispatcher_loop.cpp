// TC-INT-DP：StreamDispatcher 订阅 / 实时帧转发回环集成测试
//
// 进程内起 Gateway（内置 QTcpServer，监听 127.0.0.1:0），Gateway 订阅 / 退订 /
// 断连 / 帧上报信号接线到 StreamDispatcher 槽；QTcpSocket 主动连接模拟采集端 /
// 客户端。覆盖订阅定向广播、多客户端同通道、未订阅收不到、跨通道隔离、退订停推、
// 断连清理、下行命令码与 seq 回填、无订阅者丢弃、重复订阅去重、多通道分流。
#include <cstdint>
#include <functional>
#include <vector>

#include <gtest/gtest.h>
#include <QCoreApplication>
#include <QEventLoop>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>

#include "platform/gateway.h"
#include "platform/dispatcher.h"
#include "platform/session.h"
#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/MessageTypes.h"
#include "monitor/PayloadCodec.h"
#include "monitor/ProtocolConfig.h"
#include "monitor/ProtocolDefs.h"

using namespace monitor;
using platform::Gateway;
using platform::Session;
using platform::StreamDispatcher;

namespace {

struct DownFrame {
    Cmd cmd = Cmd::FrameDispatch;
    quint32 deviceId = 0;
    quint8 channel = 0;
    quint32 seq = 0;
    quint32 frameSeq = 0;
    qint64 ts = 0;
    QByteArray jpeg;
};

struct Receiver {
    FrameReassembler reassembler;
    std::vector<DownFrame> frames;
};

class H : public QObject {
    Q_OBJECT
public:
    Gateway gw;
    StreamDispatcher disp;
    QHash<QTcpSocket*, Receiver*> recv;
    std::vector<QTcpSocket*> conns;

    explicit H(QObject* parent = nullptr) : QObject(parent), gw(this), disp(&gw, this)
    {
        connect(&gw, &Gateway::subscribeRequested, &disp,
                [&](Session* s, quint32 id, quint8 ch, quint32 seq) { disp.onSubscribe(s, id, ch, seq); });
        connect(&gw, &Gateway::unsubscribeRequested, &disp,
                [&](Session* s, quint32 id, quint8 ch, quint32 seq) { disp.onUnsubscribe(s, id, ch, seq); });
        connect(&gw, &Gateway::sessionClosed, &disp,
                [&](Session* s) { disp.onSessionClosed(s); });
        connect(&gw, &Gateway::deviceFrameReported, &disp,
                [&](Session* s, quint32 id, quint8 ch, qint64 ts, quint32 fs, const QByteArray& j) {
                    disp.onFrameReported(s, id, ch, ts, fs, j);
                });
    }

    ~H() override
    {
        for (auto* r : recv) {
            delete r;
        }
        recv.clear();
    }

    bool listen() { return gw.listen(QStringLiteral("127.0.0.1"), 0); }

    QTcpSocket* connectClient()
    {
        auto* sk = new QTcpSocket(this);
        sk->connectToHost(QHostAddress::LocalHost, gw.serverPort());
        sk->waitForConnected(3000);
        conns.push_back(sk);
        arm(sk);
        return sk;
    }

    void arm(QTcpSocket* sk)
    {
        auto* r = new Receiver;
        recv[sk] = r;
        connect(sk, &QTcpSocket::readyRead, sk, [this, sk, r] {
            const QByteArray data = sk->readAll();
            r->reassembler.feed(reinterpret_cast<const std::uint8_t*>(data.constData()),
                                static_cast<std::size_t>(data.size()));
            DecodedFrame f;
            while (r->reassembler.pollFrame(f)) {
                DownFrame df;
                df.cmd = static_cast<Cmd>(f.cmd);
                df.deviceId = f.deviceId;
                df.channel = f.channel;
                df.seq = f.seq;
                Reader reader(f.payload.data(), f.payload.size());
                std::uint64_t ts = 0;
                std::uint32_t fs = 0;
                std::vector<std::uint8_t> jpeg;
                if (parseFramePayload(reader, ts, fs, jpeg)) {
                    df.ts = static_cast<qint64>(ts);
                    df.frameSeq = fs;
                    df.jpeg = QByteArray(reinterpret_cast<const char*>(jpeg.data()),
                                          static_cast<int>(jpeg.size()));
                }
                r->frames.push_back(df);
            }
        });
    }

    static QByteArray makeFrame(Cmd cmd, quint32 id, quint8 ch, quint32 seq,
                                const std::vector<std::uint8_t>& payload)
    {
        const auto f = encodeFrame(static_cast<std::uint16_t>(cmd), id, ch, seq, payload);
        return QByteArray(reinterpret_cast<const char*>(f.data()), static_cast<int>(f.size()));
    }

    void send(QTcpSocket* sk, Cmd cmd, quint32 id, quint8 ch, quint32 seq,
              const std::vector<std::uint8_t>& payload)
    {
        sk->write(makeFrame(cmd, id, ch, seq, payload));
        sk->flush();
    }

    void registerDevice(QTcpSocket* sk, quint32 id)
    {
        Device d = makeDevice(id, 1, 15);
        send(sk, Cmd::DeviceRegister, id, 1, 1, serializeDevice(d));
    }

    void reportFrame(QTcpSocket* sk, quint32 id, quint8 ch, quint32 frameSeq, const QByteArray& jpeg)
    {
        const auto payload = serializeFramePayload(1734153600123ull + frameSeq, frameSeq,
            reinterpret_cast<const std::uint8_t*>(jpeg.constData()), static_cast<std::size_t>(jpeg.size()));
        send(sk, Cmd::FrameReport, id, ch, frameSeq, payload);
    }

    bool waitUntil(const std::function<bool()>& cond, int ms)
    {
        if (cond()) {
            return true;
        }
        QEventLoop loop;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] { if (cond()) { loop.quit(); } });
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        poll.start(5);
        timer.start(ms);
        loop.exec();
        return cond();
    }

private:
    Device makeDevice(quint32 id, quint8 channel, quint16 fps)
    {
        Device d;
        d.deviceId = id;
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
};

QByteArray jpegBytes(std::size_t len, char fill)
{
    return QByteArray(len, fill);
}

} // namespace

// TC-INT-DP-001：订阅后设备帧只推订阅者，未订阅客户端收不到
TEST(Dispatcher, FrameOnlyToSubscriber)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectClient();
    h.registerDevice(dev, 3001);
    QTcpSocket* a = h.connectClient();
    QTcpSocket* b = h.connectClient();
    h.send(a, Cmd::Subscribe, 3001, 1, 1, {});
    ASSERT_TRUE(h.waitUntil([&] { return h.disp.subscribers(3001, 1).size() == 1; }, 3000));

    h.reportFrame(dev, 3001, 1, 7, jpegBytes(16, 0xAB));
    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[a]->frames.empty(); }, 3000));
    EXPECT_TRUE(h.recv[b]->frames.empty());
}

// TC-INT-DP-002：多客户端同通道均收到帧
TEST(Dispatcher, MultiClientBroadcastSameChannel)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectClient();
    h.registerDevice(dev, 3001);
    QTcpSocket* a = h.connectClient();
    QTcpSocket* b = h.connectClient();
    h.send(a, Cmd::Subscribe, 3001, 1, 1, {});
    h.send(b, Cmd::Subscribe, 3001, 1, 2, {});
    ASSERT_TRUE(h.waitUntil([&] { return h.disp.subscribers(3001, 1).size() == 2; }, 3000));

    h.reportFrame(dev, 3001, 1, 7, jpegBytes(16, 0xAB));
    ASSERT_TRUE(h.waitUntil([&] {
        return !h.recv[a]->frames.empty() && !h.recv[b]->frames.empty();
    }, 3000));
    EXPECT_EQ(h.recv[a]->frames.front().frameSeq, 7u);
    EXPECT_EQ(h.recv[b]->frames.front().frameSeq, 7u);
}

// TC-INT-DP-003：无订阅者时设备帧不下发
TEST(Dispatcher, NoSubscriberFrameDropped)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectClient();
    h.registerDevice(dev, 3001);
    QTcpSocket* c = h.connectClient();

    h.reportFrame(dev, 3001, 1, 7, jpegBytes(16, 0xAB));
    QTest::qWait(300);
    EXPECT_TRUE(h.recv[c]->frames.empty());
}

// TC-INT-DP-004：跨设备 / 跨通道不串流
TEST(Dispatcher, CrossChannelNoCross)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev1 = h.connectClient();
    h.registerDevice(dev1, 3001);
    QTcpSocket* dev2 = h.connectClient();
    h.registerDevice(dev2, 3002);
    QTcpSocket* a = h.connectClient();
    h.send(a, Cmd::Subscribe, 3001, 1, 1, {});
    ASSERT_TRUE(h.waitUntil([&] { return h.disp.subscribers(3001, 1).size() == 1; }, 3000));

    h.reportFrame(dev2, 3002, 2, 9, jpegBytes(16, 0xCD));
    QTest::qWait(300);
    EXPECT_TRUE(h.recv[a]->frames.empty());
}

// TC-INT-DP-005：退订后不再收后续帧
TEST(Dispatcher, UnsubscribeStopsDelivery)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectClient();
    h.registerDevice(dev, 3001);
    QTcpSocket* a = h.connectClient();
    h.send(a, Cmd::Subscribe, 3001, 1, 1, {});
    ASSERT_TRUE(h.waitUntil([&] { return h.disp.subscribers(3001, 1).size() == 1; }, 3000));

    h.send(a, Cmd::Unsubscribe, 3001, 1, 2, {});
    ASSERT_TRUE(h.waitUntil([&] { return h.disp.subscribers(3001, 1).isEmpty(); }, 3000));

    h.reportFrame(dev, 3001, 1, 7, jpegBytes(16, 0xAB));
    QTest::qWait(300);
    EXPECT_TRUE(h.recv[a]->frames.empty());
}

// TC-INT-DP-006：客户端断连退订全部通道，无悬挂下发
TEST(Dispatcher, DisconnectUnsubscribesAll)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectClient();
    h.registerDevice(dev, 3001);
    QTcpSocket* a = h.connectClient();
    h.send(a, Cmd::Subscribe, 3001, 1, 1, {});
    h.send(a, Cmd::Subscribe, 3001, 2, 2, {});
    ASSERT_TRUE(h.waitUntil([&] {
        return h.disp.subscribers(3001, 1).size() == 1 && h.disp.subscribers(3001, 2).size() == 1;
    }, 3000));

    a->close();
    ASSERT_TRUE(h.waitUntil([&] {
        return h.disp.subscribers(3001, 1).isEmpty() && h.disp.subscribers(3001, 2).isEmpty();
    }, 3000));

    h.reportFrame(dev, 3001, 1, 7, jpegBytes(16, 0xAB));
    h.reportFrame(dev, 3001, 2, 8, jpegBytes(16, 0xAB));
    QTest::qWait(300);
    EXPECT_TRUE(h.recv[a]->frames.empty());
}

// TC-INT-DP-007：下行命令码 / 载荷 / seq 回填设备帧序号
TEST(Dispatcher, DownstreamFrameCodePayloadSeq)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectClient();
    h.registerDevice(dev, 3001);
    QTcpSocket* a = h.connectClient();
    h.send(a, Cmd::Subscribe, 3001, 1, 1, {});
    ASSERT_TRUE(h.waitUntil([&] { return h.disp.subscribers(3001, 1).size() == 1; }, 3000));

    h.reportFrame(dev, 3001, 1, 7, jpegBytes(16, 0xAB));
    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[a]->frames.empty(); }, 3000));
    const auto& f = h.recv[a]->frames.front();
    EXPECT_EQ(f.cmd, Cmd::FrameDispatch);
    EXPECT_EQ(f.deviceId, 3001u);
    EXPECT_EQ(f.channel, 1u);
    EXPECT_EQ(f.seq, 7u);
    EXPECT_EQ(f.frameSeq, 7u);
    EXPECT_EQ(f.jpeg.size(), 16);
}

// TC-INT-DP-008：无订阅者设备帧丢弃，不产生下行
TEST(Dispatcher, NoSubscriberNoDownstream)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectClient();
    h.registerDevice(dev, 3001);

    h.reportFrame(dev, 3001, 1, 7, jpegBytes(16, 0xAB));
    QTest::qWait(300);
    // 无订阅者，设备侧不应收到任何下行帧；进程不崩溃即可。
    EXPECT_TRUE(h.recv[dev]->frames.empty());
}

// TC-INT-DP-009：重复订阅不重复下发
TEST(Dispatcher, DuplicateSubscribeNoDuplicateDelivery)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectClient();
    h.registerDevice(dev, 3001);
    QTcpSocket* a = h.connectClient();
    h.send(a, Cmd::Subscribe, 3001, 1, 1, {});
    h.send(a, Cmd::Subscribe, 3001, 1, 2, {});
    QTest::qWait(200);
    EXPECT_EQ(h.disp.subscribers(3001, 1).size(), 1);

    h.reportFrame(dev, 3001, 1, 7, jpegBytes(16, 0xAB));
    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[a]->frames.empty(); }, 3000));
    EXPECT_EQ(h.recv[a]->frames.size(), 1);
}

// TC-INT-DP-010：同设备多通道分别订阅，帧各归各通道
TEST(Dispatcher, MultiChannelSplitByChannel)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectClient();
    h.registerDevice(dev, 3001);
    QTcpSocket* a = h.connectClient();
    QTcpSocket* b = h.connectClient();
    h.send(a, Cmd::Subscribe, 3001, 1, 1, {});
    h.send(b, Cmd::Subscribe, 3001, 2, 2, {});
    ASSERT_TRUE(h.waitUntil([&] {
        return h.disp.subscribers(3001, 1).size() == 1 && h.disp.subscribers(3001, 2).size() == 1;
    }, 3000));

    h.reportFrame(dev, 3001, 1, 7, jpegBytes(16, 0xAB));
    h.reportFrame(dev, 3001, 2, 8, jpegBytes(16, 0xCD));
    ASSERT_TRUE(h.waitUntil([&] {
        return !h.recv[a]->frames.empty() && !h.recv[b]->frames.empty();
    }, 3000));

    EXPECT_EQ(h.recv[a]->frames.front().channel, 1u);
    EXPECT_EQ(h.recv[a]->frames.front().frameSeq, 7u);
    EXPECT_EQ(h.recv[b]->frames.front().channel, 2u);
    EXPECT_EQ(h.recv[b]->frames.front().frameSeq, 8u);
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_dispatcher_loop.moc"
