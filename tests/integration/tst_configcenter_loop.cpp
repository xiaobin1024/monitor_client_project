// TC-INT-CC：ConfigCenter 信号承接与配置下发回环集成测试
//
// 进程内起 Gateway（内部 QTcpServer，监听 127.0.0.1:0），Gateway 业务信号接线到
// ConfigCenter 槽；用 QTcpSocket 主动连接模拟采集端 / 客户端，按角色组帧写入。
// 覆盖申请下发 CmdPush、ACK 成功 / 失败回流、设备不在线不进队列、超时重发后超限、
// 多设备隔离、离线摘除待配对、载荷字段往返一致、重复 ACK 空操作。
// 不连真实对端、不弹界面。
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

#include "platform/configcenter.h"
#include "platform/gateway.h"
#include "platform/session.h"
#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/MessageTypes.h"
#include "monitor/PayloadCodec.h"
#include "monitor/ProtocolDefs.h"

using namespace monitor;
using platform::ConfigCenter;
using platform::Gateway;
using platform::Session;

namespace {

struct RespPush {
    Cmd cmd = Cmd::CmdPush;
    quint32 deviceId = 0;
    quint32 seq = 0;
    Config  config;
    std::uint8_t resultCode = 0;
    std::string  message;
};

struct Applied {
    quint32 deviceId = 0;
    bool    ok = false;
};

struct Receiver {
    FrameReassembler       reassembler;
    std::vector<RespPush>  frames;
};

Config makeConfig(quint32 deviceId, quint8 channel);
Device makeDevice(quint32 id, quint8 channel);

// 测试脚手架：持有 Gateway 与 ConfigCenter，信号接线到配置槽；为每条连接挂帧接收器。
class H : public QObject {
    Q_OBJECT
public:
    Gateway                gw;
    ConfigCenter           cc;
    QHash<QTcpSocket*, Receiver*> recv;
    std::vector<QTcpSocket*> conns;
    std::vector<Applied>   applied;
    int                    timeoutCount = 0;
    int                    expectedClients = 0;

    explicit H(QObject* parent = nullptr) : QObject(parent), gw(this), cc(&gw, this)
    {
        connect(&gw, &Gateway::configApplyReceived, &cc, &ConfigCenter::onConfigApplyReceived);
        connect(&gw, &Gateway::commandAckReceived, &cc, &ConfigCenter::onCommandAckReceived);
        connect(&gw, &Gateway::deviceOffline, &cc, &ConfigCenter::onDeviceOffline);

        connect(&cc, &ConfigCenter::configApplied, &cc,
                [&](quint32 deviceId, bool ok) { applied.push_back({deviceId, ok}); });
        connect(&cc, &ConfigCenter::configTimeout, &cc,
                [&](quint32, const Config&) { ++timeoutCount; });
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
        // 首帧定型为客户端（目录查询，本批无应答，仅用于角色定型）。
        send(sk, Cmd::DeviceListQuery, 0, 0, 1, {});
        ++expectedClients;
        waitUntil([&] { return gw.clientSessions().size() >= expectedClients; }, 3000);
        return sk;
    }

    QTcpSocket* connectDevice()
    {
        auto* sk = new QTcpSocket(this);
        sk->connectToHost(QHostAddress::LocalHost, gw.serverPort());
        sk->waitForConnected(3000);
        conns.push_back(sk);
        arm(sk);
        return sk;
    }

    // 设备先注册绑定设备号（离线摘删依赖 session 上绑定的设备号），再返回会话。
    QTcpSocket* connectRegisteredDevice(quint32 id, quint8 channel)
    {
        auto* sk = connectDevice();
        send(sk, Cmd::DeviceRegister, id, channel, 1, serializeDevice(makeDevice(id, channel)));
        waitUntil([&] { return gw.deviceSession(id) != nullptr; }, 3000);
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
                RespPush rf;
                rf.cmd = static_cast<Cmd>(f.cmd);
                rf.deviceId = f.deviceId;
                rf.seq = f.seq;
                Reader reader(f.payload.data(), f.payload.size());
                if (rf.cmd == Cmd::CmdPush) {
                    parseConfig(reader, rf.config);
                } else if (rf.cmd == Cmd::ConfigAck) {
                    parseAck(reader, rf.resultCode, rf.message);
                }
                r->frames.push_back(rf);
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

    // 取最近一条匹配设备号的下发结果（测试断言辅助）。
    bool lastApplied(quint32 deviceId, bool& ok) const
    {
        for (auto it = applied.rbegin(); it != applied.rend(); ++it) {
            if (it->deviceId == deviceId) {
                ok = it->ok;
                return true;
            }
        }
        return false;
    }

    // 取某连接上最近一条指定命令码的帧（断言辅助）。
    const RespPush* lastFrame(QTcpSocket* sk, Cmd cmd) const
    {
        auto it = recv.constFind(sk);
        if (it == recv.constEnd()) {
            return nullptr;
        }
        for (auto rit = it.value()->frames.rbegin(); rit != it.value()->frames.rend(); ++rit) {
            if (rit->cmd == cmd) {
                return &(*rit);
            }
        }
        return nullptr;
    }

    // 统计某连接上指定命令码的帧数（断言辅助）。
    int countFrames(QTcpSocket* sk, Cmd cmd) const
    {
        auto it = recv.constFind(sk);
        if (it == recv.constEnd()) {
            return 0;
        }
        int n = 0;
        for (const auto& f : it.value()->frames) {
            if (f.cmd == cmd) {
                ++n;
            }
        }
        return n;
    }
};

Config makeConfig(quint32 deviceId, quint8 channel)
{
    Config c;
    c.deviceId = deviceId;
    c.channel = channel;
    c.name = "通道";
    c.fps = 15;
    c.threshold = 80;
    c.enabled = 1;
    return c;
}

Device makeDevice(quint32 id, quint8 channel)
{
    Device d;
    d.deviceId = id;
    d.name = "测试设备";
    d.location = "本机回环";
    d.ip = "127.0.0.1";
    d.channel = channel;
    d.status = DeviceStatus::Online;
    d.fps = 15;
    d.sourceType = SourceType::Virtual;
    d.lastHeartbeat = 0;
    d.alarmFlag = 0;
    return d;
}

} // namespace

// TC-INT-CC-001：申请下发 CmdPush，设备回 ACK 成功，配对出队
TEST(ConfigCenter, ApplyPushedAndAckOk)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* cli = h.connectClient();
    QTcpSocket* dev = h.connectRegisteredDevice(3001, 1);

    h.send(cli, Cmd::ConfigApply, 3001, 1, 1, serializeConfig(makeConfig(3001, 1)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[dev]->frames.empty(); }, 3000));

    const auto& push = h.recv[dev]->frames.front();
    h.send(dev, Cmd::CmdAck, 3001, 1, push.seq,
           serializeAck(static_cast<std::uint8_t>(ResultCode::Ok), "ok"));

    ASSERT_TRUE(h.waitUntil([&] { return h.cc.pendingCount(3001) == 0; }, 3000));
    bool ok = false;
    ASSERT_TRUE(h.lastApplied(3001, ok));
    EXPECT_TRUE(ok);

    const RespPush* ack = h.lastFrame(cli, Cmd::ConfigAck);
    ASSERT_NE(ack, nullptr);
    EXPECT_EQ(ack->seq, 1u); // 回填客户端请求序号
    EXPECT_EQ(ack->resultCode, static_cast<std::uint8_t>(ResultCode::Ok));
}

// TC-INT-CC-002：设备回 ACK 失败码，上报失败
TEST(ConfigCenter, AckFailReportsFailure)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* cli = h.connectClient();
    QTcpSocket* dev = h.connectRegisteredDevice(3001, 1);

    h.send(cli, Cmd::ConfigApply, 3001, 1, 1, serializeConfig(makeConfig(3001, 1)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[dev]->frames.empty(); }, 3000));

    const auto& push = h.recv[dev]->frames.front();
    h.send(dev, Cmd::CmdAck, 3001, 1, push.seq,
           serializeAck(static_cast<std::uint8_t>(ResultCode::NoDevice), "no device"));

    ASSERT_TRUE(h.waitUntil([&] { return h.cc.pendingCount(3001) == 0; }, 3000));
    bool ok = true;
    ASSERT_TRUE(h.lastApplied(3001, ok));
    EXPECT_FALSE(ok);

    const RespPush* ack = h.lastFrame(cli, Cmd::ConfigAck);
    ASSERT_NE(ack, nullptr);
    EXPECT_EQ(ack->seq, 1u);
    EXPECT_EQ(ack->resultCode, static_cast<std::uint8_t>(ResultCode::NoDevice));
}

// TC-INT-CC-003：设备不在线申请不进重发队列，直接上报失败
TEST(ConfigCenter, OfflineDeviceNotQueued)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* cli = h.connectClient();

    h.send(cli, Cmd::ConfigApply, 3009, 1, 1, serializeConfig(makeConfig(3009, 1)));
    QTest::qWait(200);

    EXPECT_EQ(h.cc.pendingCount(3009), 0);
    bool ok = true;
    ASSERT_TRUE(h.lastApplied(3009, ok));
    EXPECT_FALSE(ok);

    const RespPush* ack = h.lastFrame(cli, Cmd::ConfigAck);
    ASSERT_NE(ack, nullptr);
    EXPECT_EQ(ack->seq, 1u);
    EXPECT_EQ(ack->resultCode, static_cast<std::uint8_t>(ResultCode::NoDevice));
}

// TC-INT-CC-004：超时未 ACK 重发后达上限，上报失败并发 configTimeout
TEST(ConfigCenter, RetryThenExpire)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* cli = h.connectClient();
    QTcpSocket* dev = h.connectRegisteredDevice(3001, 1);
    h.cc.setTimeout(150);
    h.cc.setMaxRetries(1); // 首条 + 1 次重发后超限

    h.send(cli, Cmd::ConfigApply, 3001, 1, 1, serializeConfig(makeConfig(3001, 1)));

    // 首条下发 + 一次重发
    ASSERT_TRUE(h.waitUntil([&] { return h.recv[dev]->frames.size() >= 2; }, 3000));
    ASSERT_TRUE(h.waitUntil([&] { return h.timeoutCount == 1 && h.cc.pendingCount(3001) == 0; }, 3000));

    bool ok = true;
    ASSERT_TRUE(h.lastApplied(3001, ok));
    EXPECT_FALSE(ok);

    const RespPush* ack = h.lastFrame(cli, Cmd::ConfigAck);
    ASSERT_NE(ack, nullptr);
    EXPECT_EQ(ack->seq, 1u);
    EXPECT_EQ(ack->resultCode, static_cast<std::uint8_t>(ResultCode::BusyTimeout));
}

// TC-INT-CC-005：多设备配对隔离，只回 3001 的 ACK，3002 仍待配对
TEST(ConfigCenter, MultiDeviceIsolated)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* cli = h.connectClient();
    QTcpSocket* d1 = h.connectRegisteredDevice(3001, 1);
    QTcpSocket* d2 = h.connectRegisteredDevice(3002, 1);

    h.send(cli, Cmd::ConfigApply, 3001, 1, 1, serializeConfig(makeConfig(3001, 1)));
    h.send(cli, Cmd::ConfigApply, 3002, 1, 2, serializeConfig(makeConfig(3002, 1)));
    ASSERT_TRUE(h.waitUntil([&] { return h.recv[d1]->frames.size() == 1 && h.recv[d2]->frames.size() == 1; }, 3000));

    const auto& push1 = h.recv[d1]->frames.front();
    h.send(d1, Cmd::CmdAck, 3001, 1, push1.seq,
           serializeAck(static_cast<std::uint8_t>(ResultCode::Ok), "ok"));

    ASSERT_TRUE(h.waitUntil([&] { return h.cc.pendingCount(3001) == 0; }, 3000));
    EXPECT_EQ(h.cc.pendingCount(3002), 1);
    bool ok = false;
    ASSERT_TRUE(h.lastApplied(3001, ok));
    EXPECT_TRUE(ok);
}

// TC-INT-CC-006：设备离线摘除其待配对条目，后续不再向其重发
TEST(ConfigCenter, OfflineRemovesPending)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* cli = h.connectClient();
    QTcpSocket* dev = h.connectRegisteredDevice(3001, 1);

    h.send(cli, Cmd::ConfigApply, 3001, 1, 1, serializeConfig(makeConfig(3001, 1)));
    ASSERT_TRUE(h.waitUntil([&] { return h.cc.pendingCount(3001) == 1; }, 3000));

    dev->close();
    ASSERT_TRUE(h.waitUntil([&] { return h.cc.pendingCount(3001) == 0; }, 3000));

    const RespPush* ack = h.lastFrame(cli, Cmd::ConfigAck);
    ASSERT_NE(ack, nullptr);
    EXPECT_EQ(ack->resultCode, static_cast<std::uint8_t>(ResultCode::NoDevice));
}

// TC-INT-CC-007：CmdPush 载荷字段往返一致，无缺字段 / 越界
TEST(ConfigCenter, PayloadRoundTripConsistent)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* cli = h.connectClient();
    QTcpSocket* dev = h.connectRegisteredDevice(3007, 4);

    Config cfg = makeConfig(3007, 4);
    cfg.name = "南门通道";
    cfg.fps = 25;
    cfg.threshold = 90;
    cfg.enabled = 1;
    h.send(cli, Cmd::ConfigApply, 3007, 4, 1, serializeConfig(cfg));

    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[dev]->frames.empty(); }, 3000));
    const Config& got = h.recv[dev]->frames.front().config;
    EXPECT_EQ(got.deviceId, 3007u);
    EXPECT_EQ(got.channel, 4u);
    EXPECT_EQ(got.name, std::string("南门通道"));
    EXPECT_EQ(got.fps, 25u);
    EXPECT_EQ(got.threshold, 90u);
    EXPECT_EQ(got.enabled, 1u);
}

// TC-INT-CC-008：重复 ACK 同一 seq 为空操作，不重复触发结果信号
TEST(ConfigCenter, DuplicateAckIsNoop)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* cli = h.connectClient();
    QTcpSocket* dev = h.connectRegisteredDevice(3001, 1);

    h.send(cli, Cmd::ConfigApply, 3001, 1, 1, serializeConfig(makeConfig(3001, 1)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[dev]->frames.empty(); }, 3000));
    const auto& push = h.recv[dev]->frames.front();

    h.send(dev, Cmd::CmdAck, 3001, 1, push.seq,
           serializeAck(static_cast<std::uint8_t>(ResultCode::Ok), "ok"));
    ASSERT_TRUE(h.waitUntil([&] { return h.cc.pendingCount(3001) == 0; }, 3000));
    const int firstCount = static_cast<int>(h.applied.size());
    const int ackCount = h.countFrames(cli, Cmd::ConfigAck);
    ASSERT_EQ(ackCount, 1);

    // 重复回同一 seq 的 ACK
    h.send(dev, Cmd::CmdAck, 3001, 1, push.seq,
           serializeAck(static_cast<std::uint8_t>(ResultCode::Ok), "ok"));
    QTest::qWait(200);
    EXPECT_EQ(static_cast<int>(h.applied.size()), firstCount);
    EXPECT_EQ(h.countFrames(cli, Cmd::ConfigAck), ackCount);
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_configcenter_loop.moc"
