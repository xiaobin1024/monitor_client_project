// TC-INT-AC：AlertCenter 信号承接与告警广播回环集成测试
//
// 进程内起 Gateway（内部 QTcpServer，监听 127.0.0.1:0），Gateway 业务信号接线到
// AlertCenter 槽；用 QTcpSocket 主动连接模拟采集端 / 客户端，按角色组帧写入。
// 覆盖告警上报入表并广播、多设备隔离、客户端确认回流状态流转、确认不存在不崩溃、
// 设备离线按设备清空、离线重连空表重累积、多客户端广播、载荷字段往返一致。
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

#include "platform/alertcenter.h"
#include "platform/gateway.h"
#include "platform/session.h"
#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/MessageTypes.h"
#include "monitor/PayloadCodec.h"
#include "monitor/ProtocolDefs.h"

using namespace monitor;
using platform::AlertCenter;
using platform::Gateway;
using platform::Session;

namespace {

struct RespAlert {
    Cmd cmd = Cmd::AlertDispatch;
    quint32 deviceId = 0;
    quint32 seq = 0;
    Alert alert;
};

struct Receiver {
    FrameReassembler reassembler;
    std::vector<RespAlert> frames;
};

Alert makeAlert(quint32 deviceId, quint8 channel, AlertType type, AlertLevel level,
                quint64 ts, const char* message);
Device makeDevice(quint32 id, quint8 channel);

// 测试脚手架：持有 Gateway 与 AlertCenter，信号接线到告警槽；为每条连接挂帧接收器。
class H : public QObject {
    Q_OBJECT
public:
    Gateway gw;
    AlertCenter ac;
    QHash<QTcpSocket*, Receiver*> recv;
    std::vector<QTcpSocket*> conns;
    int expectedClients = 0;

    explicit H(QObject* parent = nullptr) : QObject(parent), gw(this), ac(&gw, this)
    {
        connect(&gw, &Gateway::alertReported, &ac, &AlertCenter::onAlertReported);
        connect(&gw, &Gateway::alertAckReceived, &ac, &AlertCenter::onAlertAckReceived);
        connect(&gw, &Gateway::deviceOffline, &ac, &AlertCenter::onDeviceOffline);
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
        // 等待会话被 Gateway 定型并入客户端索引，避免广播早于入表落空。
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
                RespAlert rf;
                rf.cmd = static_cast<Cmd>(f.cmd);
                rf.deviceId = f.deviceId;
                rf.seq = f.seq;
                Reader reader(f.payload.data(), f.payload.size());
                parseAlert(reader, rf.alert);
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

Alert makeAlert(quint32 deviceId, quint8 channel, AlertType type, AlertLevel level,
                quint64 ts, const char* message)
{
    Alert a;
    a.deviceId = deviceId;
    a.channel = channel;
    a.type = type;
    a.level = level;
    a.timestamp = ts;
    a.status = AlertStatus::Pending;
    a.message = message;
    return a;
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

// TC-INT-AC-001：告警上报入表并广播客户端，字段一致
TEST(AlertCenter, ReportUpsertedAndBroadcast)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* a = h.connectClient();
    QTcpSocket* d = h.connectRegisteredDevice(3001, 1);
    const Alert alert = makeAlert(3001, 1, AlertType::OverLimit, AlertLevel::High,
                                  1734153600123ull, "越限");
    h.send(d, Cmd::AlertReport, 3001, 1, 1, serializeAlert(alert));

    ASSERT_TRUE(h.waitUntil([&] { return h.ac.list(3001).size() == 1; }, 3000));
    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[a]->frames.empty(); }, 3000));

    const auto& rf = h.recv[a]->frames.front();
    EXPECT_EQ(rf.cmd, Cmd::AlertDispatch);
    EXPECT_EQ(rf.alert.deviceId, 3001u);
    EXPECT_EQ(rf.alert.channel, 1u);
    EXPECT_EQ(rf.alert.type, AlertType::OverLimit);
    EXPECT_EQ(rf.alert.level, AlertLevel::High);
    EXPECT_EQ(rf.alert.status, AlertStatus::Pending);
    EXPECT_EQ(rf.alert.message, std::string("越限"));
}

// TC-INT-AC-002：多设备多告警入表按设备隔离，不串号
TEST(AlertCenter, MultiDeviceIsolated)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d1 = h.connectRegisteredDevice(3001, 1);
    QTcpSocket* d2 = h.connectRegisteredDevice(3002, 1);
    h.send(d1, Cmd::AlertReport, 3001, 1, 1,
           serializeAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, 1734153600123ull, "a")));
    h.send(d1, Cmd::AlertReport, 3001, 2, 2,
           serializeAlert(makeAlert(3001, 2, AlertType::Detect, AlertLevel::Low, 1734153600124ull, "b")));
    h.send(d2, Cmd::AlertReport, 3002, 1, 3,
           serializeAlert(makeAlert(3002, 1, AlertType::Detect, AlertLevel::Low, 1734153600125ull, "c")));

    ASSERT_TRUE(h.waitUntil([&] { return h.ac.list(0).size() == 3; }, 3000));
    const auto d3001 = h.ac.list(3001);
    const auto d3002 = h.ac.list(3002);
    ASSERT_EQ(d3001.size(), 2);
    ASSERT_EQ(d3002.size(), 1);
    for (const auto& a : d3001) {
        EXPECT_EQ(a.deviceId, 3001u);
    }
    EXPECT_EQ(d3002.front().deviceId, 3002u);
}

// TC-INT-AC-003：客户端确认回流，状态流转并广播变更，seq 回填
TEST(AlertCenter, AckTransitionsAndBroadcastsSeq)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* a = h.connectClient();
    QTcpSocket* d = h.connectRegisteredDevice(3001, 1);
    h.send(d, Cmd::AlertReport, 3001, 1, 1,
           serializeAlert(makeAlert(3001, 1, AlertType::OverLimit, AlertLevel::Medium,
                                    1734153600123ull, "越限")));
    ASSERT_TRUE(h.waitUntil([&] { return h.ac.list(3001).size() == 1; }, 3000));
    const quint32 alarmId = h.ac.list(3001).front().alarmId;

    // 清掉新告警首条广播，便于只校验变更帧。
    h.recv[a]->frames.clear();
    h.send(a, Cmd::AlertAck, 0, 0, 21,
           serializeAlertAck(alarmId, static_cast<std::uint8_t>(AlertStatus::Acked)));

    ASSERT_TRUE(h.waitUntil([&] { return h.ac.get(alarmId).status == AlertStatus::Acked; }, 3000));
    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[a]->frames.empty(); }, 3000));

    const auto& rf = h.recv[a]->frames.front();
    EXPECT_EQ(rf.seq, 21u);
    EXPECT_EQ(rf.alert.status, AlertStatus::Acked);
    EXPECT_EQ(rf.alert.alarmId, alarmId);
}

// TC-INT-AC-004：确认不存在告警不崩溃、不产生异常下行帧、表无新增
TEST(AlertCenter, AckMissingNoop)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* a = h.connectClient();
    h.send(a, Cmd::AlertAck, 0, 0, 22,
           serializeAlertAck(99999, static_cast<std::uint8_t>(AlertStatus::Acked)));

    QTest::qWait(300);
    EXPECT_TRUE(h.ac.list(0).isEmpty());
    EXPECT_TRUE(h.recv[a]->frames.empty());
}

// TC-INT-AC-005：设备离线清空其告警，其他设备保留
TEST(AlertCenter, OfflineClearsDeviceKeepsOthers)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d1 = h.connectRegisteredDevice(3001, 1);
    QTcpSocket* d2 = h.connectRegisteredDevice(3002, 1);
    h.send(d1, Cmd::AlertReport, 3001, 1, 1,
           serializeAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, 1734153600123ull, "a")));
    h.send(d1, Cmd::AlertReport, 3001, 1, 2,
           serializeAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, 1734153600124ull, "b")));
    h.send(d2, Cmd::AlertReport, 3002, 1, 3,
           serializeAlert(makeAlert(3002, 1, AlertType::Detect, AlertLevel::Low, 1734153600125ull, "c")));
    ASSERT_TRUE(h.waitUntil([&] { return h.ac.list(0).size() == 3; }, 3000));

    d1->close();
    ASSERT_TRUE(h.waitUntil([&] { return h.ac.list(3001).isEmpty(); }, 3000));
    ASSERT_EQ(h.ac.list(3002).size(), 1);
    EXPECT_EQ(h.ac.list(3002).front().deviceId, 3002u);
}

// TC-INT-AC-006：离线重连后空表重新累积，遗留告警不带回
TEST(AlertCenter, ReconnectRebuildsEmptyTable)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d1 = h.connectRegisteredDevice(3001, 1);
    h.send(d1, Cmd::AlertReport, 3001, 1, 1,
           serializeAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, 1734153600123ull, "旧")));
    ASSERT_TRUE(h.waitUntil([&] { return h.ac.list(3001).size() == 1; }, 3000));

    d1->close();
    ASSERT_TRUE(h.waitUntil([&] { return h.ac.list(3001).isEmpty(); }, 3000));

    // 重连注册后再上报一条新告警。
    QTcpSocket* d1b = h.connectRegisteredDevice(3001, 1);
    h.send(d1b, Cmd::AlertReport, 3001, 1, 3,
           serializeAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, 1734153600999ull, "新")));

    ASSERT_TRUE(h.waitUntil([&] { return h.ac.list(3001).size() == 1; }, 3000));
    const auto alerts = h.ac.list(3001);
    ASSERT_EQ(alerts.size(), 1);
    EXPECT_EQ(alerts.front().message, std::string("新"));
}

// TC-INT-AC-007：新告警广播全部在线客户端，载荷一致
TEST(AlertCenter, BroadcastAllOnlineClients)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* a = h.connectClient();
    QTcpSocket* b = h.connectClient();
    QTcpSocket* d = h.connectRegisteredDevice(3001, 1);
    h.send(d, Cmd::AlertReport, 3001, 1, 1,
           serializeAlert(makeAlert(3001, 1, AlertType::OverLimit, AlertLevel::High,
                                    1734153600123ull, "越限")));

    ASSERT_TRUE(h.waitUntil([&] {
        return !h.recv[a]->frames.empty() && !h.recv[b]->frames.empty();
    }, 3000));
    ASSERT_EQ(h.recv[a]->frames.size(), 1);
    ASSERT_EQ(h.recv[b]->frames.size(), 1);
    EXPECT_EQ(h.recv[a]->frames.front().alert.message, h.recv[b]->frames.front().alert.message);
    EXPECT_EQ(h.recv[a]->frames.front().alert.deviceId, h.recv[b]->frames.front().alert.deviceId);
}

// TC-INT-AC-008：告警载荷字段往返一致，无缺字段 / 越界
TEST(AlertCenter, PayloadRoundTripConsistent)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* a = h.connectClient();
    QTcpSocket* d = h.connectRegisteredDevice(3007, 4);
    const Alert alert = makeAlert(3007, 4, AlertType::Offline, AlertLevel::Medium,
                                  1734153600555ull, "设备离线告警");
    h.send(d, Cmd::AlertReport, 3007, 4, 1, serializeAlert(alert));

    ASSERT_TRUE(h.waitUntil([&] { return !h.recv[a]->frames.empty(); }, 3000));
    const Alert& got = h.recv[a]->frames.front().alert;
    EXPECT_EQ(got.deviceId, 3007u);
    EXPECT_EQ(got.channel, 4u);
    EXPECT_EQ(got.type, AlertType::Offline);
    EXPECT_EQ(got.level, AlertLevel::Medium);
    EXPECT_EQ(got.timestamp, 1734153600555ull);
    EXPECT_EQ(got.message, std::string("设备离线告警"));
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_alertcenter_loop.moc"
