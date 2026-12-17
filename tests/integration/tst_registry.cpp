// TC-INT-DR：DeviceRegistry 信号承接与目录应答回环集成测试
//
// 进程内起 Gateway（内部 QTcpServer，监听 127.0.0.1:0），Gateway 业务信号接线到
// DeviceRegistry 槽；用 QTcpSocket 主动连接模拟采集端 / 客户端，按角色组帧写入。
// 覆盖注册入表、多设备并发、心跳刷新、未知心跳丢弃、离线摘除、目录查询应答与回填 seq、
// 多客户端并发查询、断线重连去重、应答只回查询客户端。不连真实对端、不弹界面。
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
#include "platform/registry.h"
#include "platform/session.h"
#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/MessageTypes.h"
#include "monitor/PayloadCodec.h"
#include "monitor/ProtocolConfig.h"
#include "monitor/ProtocolDefs.h"

using namespace monitor;
using platform::DeviceRegistry;
using platform::Gateway;
using platform::Session;

namespace {

struct RespFrame {
    Cmd cmd = Cmd::DeviceListResp;
    quint32 deviceId = 0;
    quint32 seq = 0;
    std::vector<Device> devices;
};

struct Receiver {
    FrameReassembler reassembler;
    std::vector<RespFrame> frames;
};

// 测试脚手架：持有 Gateway 与 Registry，信号接线到目录槽；为每条连接挂帧接收器。
class H : public QObject {
    Q_OBJECT
public:
    Gateway gw;
    DeviceRegistry reg;
    QHash<QTcpSocket*, Receiver*> recv;
    std::vector<QTcpSocket*> conns;

    explicit H(QObject* parent = nullptr) : QObject(parent), gw(this), reg(&gw, this)
    {
        connect(&gw, &Gateway::deviceRegistered, &reg, [&](Session*, const Device& d) { reg.onRegistered(d); });
        connect(&gw, &Gateway::deviceHeartbeat, &reg, [&](Session*, quint32 id, const Device& d) { reg.onHeartbeat(id, d); });
        connect(&gw, &Gateway::deviceOffline, &reg, [&](quint32 id, quint8) { reg.onOffline(id); });
        connect(&gw, &Gateway::deviceListQueryReceived, &reg, [&](Session* s, quint32 seq) { reg.onListQuery(s, seq); });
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
                RespFrame rf;
                rf.cmd = static_cast<Cmd>(f.cmd);
                rf.deviceId = f.deviceId;
                rf.seq = f.seq;
                Reader reader(f.payload.data(), f.payload.size());
                parseDeviceList(reader, rf.devices);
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
};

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

} // namespace

// TC-INT-DR-001：设备注册入表，字段与注册帧一致
TEST(Registry, DeviceRegisteredUpserted)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));

    ASSERT_TRUE(h.waitUntil([&] { return h.reg.exists(3001); }, 3000));
    const Device d = h.reg.get(3001);
    EXPECT_EQ(d.deviceId, 3001u);
    EXPECT_EQ(d.fps, 15u);
    EXPECT_EQ(d.name, std::string("测试设备"));
}

// TC-INT-DR-002：多设备并发注册，目录数量 / 字段一致、无重复
TEST(Registry, MultiDeviceRegisteredConsistent)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s1 = h.connectClient();
    QTcpSocket* s2 = h.connectClient();
    QTcpSocket* s3 = h.connectClient();
    h.send(s1, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    h.send(s2, Cmd::DeviceRegister, 3002, 1, 2, serializeDevice(makeDevice(3002, 1, 12)));
    h.send(s3, Cmd::DeviceRegister, 3003, 1, 3, serializeDevice(makeDevice(3003, 1, 10)));

    ASSERT_TRUE(h.waitUntil([&] { return h.reg.list().size() == 3; }, 3000));
    EXPECT_EQ(h.reg.list().size(), 3);
    EXPECT_EQ(h.reg.get(3001).fps, 15u);
    EXPECT_EQ(h.reg.get(3002).fps, 12u);
    EXPECT_EQ(h.reg.get(3003).fps, 10u);
}

// TC-INT-DR-003：心跳刷新帧率与心跳时间戳，条目仍在
TEST(Registry, HeartbeatRefreshesEntry)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return h.reg.exists(3001); }, 3000));

    Device hb = makeDevice(3001, 1, 12);
    hb.lastHeartbeat = 1734153600123ull;
    h.send(s, Cmd::Heartbeat, 3001, 1, 9, serializeHeartbeat(hb));

    ASSERT_TRUE(h.waitUntil([&] { return h.reg.get(3001).fps == 12u; }, 3000));
    const Device d = h.reg.get(3001);
    EXPECT_EQ(d.fps, 12u);
    EXPECT_EQ(d.lastHeartbeat, 1734153600123ull);
    EXPECT_TRUE(h.reg.exists(3001));
}

// TC-INT-DR-004：未知设备心跳丢弃，不补登
TEST(Registry, UnknownHeartbeatDropped)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::Heartbeat, 3001, 1, 9, serializeHeartbeat(makeDevice(3001, 1, 15)));

    QTest::qWait(300);
    EXPECT_FALSE(h.reg.exists(3001));
    EXPECT_TRUE(h.reg.list().isEmpty());
}

// TC-INT-DR-005：设备离线即摘除，不保留置灰条目
TEST(Registry, OfflineRemovesEntry)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return h.reg.exists(3001); }, 3000));

    s->close();
    ASSERT_TRUE(h.waitUntil([&] { return !h.reg.exists(3001); }, 3000));
    EXPECT_FALSE(h.reg.exists(3001));
    EXPECT_TRUE(h.reg.list().isEmpty());
}

// TC-INT-DR-006：单客户端查询收到应答，列表一致，seq=21 回填
TEST(Registry, ListQueryAnsweredToClient)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d1 = h.connectClient();
    QTcpSocket* d2 = h.connectClient();
    h.send(d1, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    h.send(d2, Cmd::DeviceRegister, 3002, 1, 2, serializeDevice(makeDevice(3002, 1, 12)));
    ASSERT_TRUE(h.waitUntil([&] { return h.reg.list().size() == 2; }, 3000));

    QTcpSocket* c = h.connectClient();
    h.send(c, Cmd::DeviceListQuery, 0, 0, 21, {});

    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[c]->frames.empty(); }, 3000));
    const auto& rf = h.recv[c]->frames.front();
    EXPECT_EQ(rf.cmd, Cmd::DeviceListResp);
    EXPECT_EQ(rf.seq, 21u);
    ASSERT_EQ(rf.devices.size(), 2);
}

// TC-INT-DR-007：空目录查询应答数量 0，seq=22 回填
TEST(Registry, EmptyListQueryAnsweredZero)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* c = h.connectClient();
    h.send(c, Cmd::DeviceListQuery, 0, 0, 22, {});

    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[c]->frames.empty(); }, 3000));
    const auto& rf = h.recv[c]->frames.front();
    EXPECT_EQ(rf.cmd, Cmd::DeviceListResp);
    EXPECT_EQ(rf.seq, 22u);
    EXPECT_EQ(rf.devices.size(), 0);
}

// TC-INT-DR-008：多客户端并发查询各收应答，seq 不串号
TEST(Registry, MultiClientConcurrentQueriesNoCross)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d1 = h.connectClient();
    QTcpSocket* d2 = h.connectClient();
    h.send(d1, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    h.send(d2, Cmd::DeviceRegister, 3002, 1, 2, serializeDevice(makeDevice(3002, 1, 12)));
    ASSERT_TRUE(h.waitUntil([&] { return h.reg.list().size() == 2; }, 3000));

    QTcpSocket* c1 = h.connectClient();
    QTcpSocket* c2 = h.connectClient();
    h.send(c1, Cmd::DeviceListQuery, 0, 0, 23, {});
    h.send(c2, Cmd::DeviceListQuery, 0, 0, 24, {});

    ASSERT_TRUE(h.waitUntil([&] {
        return !h.recv[c1]->frames.empty() && !h.recv[c2]->frames.empty();
    }, 3000));
    EXPECT_EQ(h.recv[c1]->frames.front().seq, 23u);
    EXPECT_EQ(h.recv[c2]->frames.front().seq, 24u);
    EXPECT_EQ(h.recv[c1]->frames.front().devices.size(), 2);
    EXPECT_EQ(h.recv[c2]->frames.front().devices.size(), 2);
}

// TC-INT-DR-009：同号断线重连不产生重复条目
TEST(Registry, ReconnectSameIdNoDuplicate)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return h.reg.exists(3001); }, 3000));

    s->close();
    ASSERT_TRUE(h.waitUntil([&] { return !h.reg.exists(3001); }, 3000));

    QTcpSocket* s2 = h.connectClient();
    h.send(s2, Cmd::DeviceRegister, 3001, 1, 2, serializeDevice(makeDevice(3001, 1, 12)));
    ASSERT_TRUE(h.waitUntil([&] { return h.reg.exists(3001); }, 3000));

    EXPECT_EQ(h.reg.list().size(), 1);
    EXPECT_EQ(h.reg.get(3001).fps, 12u);
}

// TC-INT-DR-010：目录应答只回查询客户端，设备连接收不到 Resp
TEST(Registry, AnswerOnlyToQueryClient)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d = h.connectClient();
    h.send(d, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return h.reg.exists(3001); }, 3000));

    QTcpSocket* c = h.connectClient();
    h.send(c, Cmd::DeviceListQuery, 0, 0, 21, {});
    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[c]->frames.empty(); }, 3000));

    EXPECT_EQ(h.recv[c]->frames.front().cmd, Cmd::DeviceListResp);
    QTest::qWait(200);
    EXPECT_TRUE(h.recv[d]->frames.empty());
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_registry.moc"
