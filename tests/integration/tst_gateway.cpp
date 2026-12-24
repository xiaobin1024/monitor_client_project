// TC-INT-GW：平台 Gateway 本地回环集成测试
//
// 进程内起一个 Gateway（内部 QTcpServer，监听 127.0.0.1:0 系统分配端口）；
// 用多条 QTcpSocket 主动连接模拟采集端 / 客户端，按角色组帧写入；Gateway
// 各业务信号由 lambda 收集到容器，断言来源 Session* 与帧头 / 载荷字段。
// 覆盖多设备 / 多客户端并发登记、角色定型、设备侧 / 客户端侧帧分发、多连接
// 隔离、定向下行、断连清理与停止。不连真实对端、不弹界面。
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <vector>

#include <gtest/gtest.h>
#include <QCoreApplication>
#include <QEventLoop>
#include <QHostAddress>
#include <QObject>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>

#include "platform/gateway.h"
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

namespace {

// ---- 各业务信号收集记录 ----
struct RegRec { Session* s; Device d; };
struct HbRec { Session* s; quint32 deviceId; Device d; };
struct FrameRec { Session* s; quint32 deviceId; quint8 channel; qint64 ts; quint32 frameSeq; QByteArray jpeg; };
struct SegRec { Session* s; Record r; };
struct AlertRec { Session* s; Alert a; };
struct OfflineRec { quint32 deviceId; quint8 reason; };
struct ListQueryRec { Session* s; quint32 seq; };
struct SubRec { Session* s; quint32 deviceId; quint8 channel; quint32 seq; };
struct PlayRec { Session* s; quint32 deviceId; quint8 channel; qint64 startTs; qint64 endTs; quint32 seq; };
struct AckRec { Session* s; quint32 alarmId; quint32 seq; };
struct CfgRec { Session* s; quint32 deviceId; Config c; quint32 seq; };

// 测试脚手架：持有 Gateway，连接信号到收集容器，提供主动连接 / 组帧发送 / 条件等待。
class H : public QObject {
    Q_OBJECT
public:
    Gateway gw;

    std::vector<RegRec>        regs;
    std::vector<HbRec>         hbs;
    std::vector<FrameRec>       frames;
    std::vector<SegRec>        segs;
    std::vector<AlertRec>      alerts;
    std::vector<OfflineRec>    offlines;
    std::vector<Session*>      clientConnected;
    std::vector<Session*>      clientDisconnected;
    std::vector<ListQueryRec> listQueries;
    std::vector<SubRec>        subs;
    std::vector<SubRec>        unsubs;
    std::vector<PlayRec>       plays;
    std::vector<AckRec>        acks;
    std::vector<CfgRec>        cfgs;
    std::vector<Session*>      closed;
    std::vector<QTcpSocket*>   conns;

    explicit H(QObject* parent = nullptr) : QObject(parent), gw(this)
    {
        connect(&gw, &Gateway::deviceRegistered, this,
                [&](Session* s, const Device& d) { regs.push_back({s, d}); });
        connect(&gw, &Gateway::deviceHeartbeat, this,
                [&](Session* s, quint32 id, const Device& d) { hbs.push_back({s, id, d}); });
        connect(&gw, &Gateway::deviceFrameReported, this,
                [&](Session* s, quint32 id, quint8 ch, qint64 ts, quint32 fs, const QByteArray& j) {
                    frames.push_back({s, id, ch, ts, fs, j});
                });
        connect(&gw, &Gateway::deviceSegmentReported, this,
                [&](Session* s, const Record& r) { segs.push_back({s, r}); });
        connect(&gw, &Gateway::alertReported, this,
                [&](Session* s, const Alert& a) { alerts.push_back({s, a}); });
        connect(&gw, &Gateway::deviceOffline, this,
                [&](quint32 id, quint8 reason) { offlines.push_back({id, reason}); });
        connect(&gw, &Gateway::clientConnected, this,
                [&](Session* s) { clientConnected.push_back(s); });
        connect(&gw, &Gateway::clientDisconnected, this,
                [&](Session* s) { clientDisconnected.push_back(s); });
        connect(&gw, &Gateway::deviceListQueryReceived, this,
                [&](Session* s, quint32 seq) { listQueries.push_back({s, seq}); });
        connect(&gw, &Gateway::subscribeRequested, this,
                [&](Session* s, quint32 id, quint8 ch, quint32 seq) { subs.push_back({s, id, ch, seq}); });
        connect(&gw, &Gateway::unsubscribeRequested, this,
                [&](Session* s, quint32 id, quint8 ch, quint32 seq) { unsubs.push_back({s, id, ch, seq}); });
        connect(&gw, &Gateway::playbackQueryReceived, this,
                [&](Session* s, quint32 id, quint8 ch, qint64 st, qint64 et, quint32 seq) {
                    plays.push_back({s, id, ch, st, et, seq});
                });
        connect(&gw, &Gateway::alertAckReceived, this,
                [&](Session* s, quint32 aid, quint32 seq) { acks.push_back({s, aid, seq}); });
        connect(&gw, &Gateway::configApplyReceived, this,
                [&](Session* s, quint32 id, const Config& c, quint32 seq) {
                    cfgs.push_back({s, id, c, seq});
                });
        connect(&gw, &Gateway::sessionClosed, this,
                [&](Session* s) { closed.push_back(s); });
    }

    bool listen() { return gw.listen(QStringLiteral("127.0.0.1"), 0); }

    QTcpSocket* connectClient()
    {
        auto* sk = new QTcpSocket(this);
        sk->connectToHost(QHostAddress::LocalHost, gw.serverPort());
        sk->waitForConnected(3000);
        conns.push_back(sk);
        return sk;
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

Record makeRecord(quint32 recordId, quint32 deviceId)
{
    Record r;
    r.recordId = recordId;
    r.deviceId = deviceId;
    r.channel = 1;
    r.startTs = 1734153600000ull;
    r.endTs = 1734153660000ull;
    r.filePath = "seg_7.mp4";
    r.frameCount = 30;
    return r;
}

Alert makeAlert(quint32 alarmId, quint32 deviceId)
{
    Alert a;
    a.alarmId = alarmId;
    a.deviceId = deviceId;
    a.channel = 1;
    a.type = AlertType::Offline;
    a.level = AlertLevel::High;
    a.timestamp = 1734153600123ull;
    a.status = AlertStatus::Pending;
    a.message = "测试告警";
    return a;
}

Config makeConfig(quint32 deviceId)
{
    Config c;
    c.deviceId = deviceId;
    c.channel = 1;
    c.name = "通道一";
    c.fps = 15;
    c.threshold = 80;
    c.enabled = 1;
    return c;
}

std::vector<std::uint8_t> jpegBytes(std::size_t len, char fill)
{
    return std::vector<std::uint8_t>(len, static_cast<std::uint8_t>(fill));
}

} // namespace

// TC-INT-GW-001：监听成功与连接可建立（首帧前未定型，不进业务索引）
TEST(Gateway, ListenAndConnectionEstablished)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* sk = h.connectClient();
    ASSERT_TRUE(sk->waitForConnected(3000));
    QTest::qWait(200);
    // 未定型会话不进设备表 / 客户端列表，也不产生业务信号。
    EXPECT_EQ(h.gw.sessionCount(), 0);
    EXPECT_TRUE(h.regs.empty() && h.hbs.empty() && h.subs.empty());
}

// TC-INT-GW-002：多设备并发接入并按号登记
TEST(Gateway, MultiDeviceRegisteredByDeviceId)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s1 = h.connectClient();
    QTcpSocket* s2 = h.connectClient();
    QTcpSocket* s3 = h.connectClient();

    h.send(s1, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    h.send(s2, Cmd::DeviceRegister, 3002, 1, 2, serializeDevice(makeDevice(3002, 1, 15)));
    h.send(s3, Cmd::DeviceRegister, 3003, 1, 3, serializeDevice(makeDevice(3003, 1, 15)));

    ASSERT_TRUE(h.waitUntil([&] { return h.regs.size() == 3; }, 3000));
    EXPECT_EQ(h.gw.sessionCount(), 3);
    EXPECT_NE(h.gw.deviceSession(3001), nullptr);
    EXPECT_NE(h.gw.deviceSession(3002), nullptr);
    EXPECT_NE(h.gw.deviceSession(3003), nullptr);
}

// TC-INT-GW-003：多客户端并发接入并登记列表
TEST(Gateway, MultiClientRegisteredToList)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* c1 = h.connectClient();
    QTcpSocket* c2 = h.connectClient();
    QTcpSocket* c3 = h.connectClient();

    h.send(c1, Cmd::DeviceListQuery, 0, 0, 21, {});
    h.send(c2, Cmd::DeviceListQuery, 0, 0, 22, {});
    h.send(c3, Cmd::DeviceListQuery, 0, 0, 23, {});

    ASSERT_TRUE(h.waitUntil([&] { return h.clientConnected.size() == 3; }, 3000));
    EXPECT_EQ(h.gw.clientSessions().size(), 3);
    EXPECT_EQ(h.gw.sessionCount(), 3);
}

// TC-INT-GW-004：设备 + 客户端混合并发接入
TEST(Gateway, MixedDeviceAndClientConcurrent)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d1 = h.connectClient();
    QTcpSocket* d2 = h.connectClient();
    QTcpSocket* c1 = h.connectClient();
    QTcpSocket* c2 = h.connectClient();
    QTcpSocket* c3 = h.connectClient();

    h.send(d1, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    h.send(d2, Cmd::DeviceRegister, 3002, 1, 2, serializeDevice(makeDevice(3002, 1, 15)));
    h.send(c1, Cmd::DeviceListQuery, 0, 0, 21, {});
    h.send(c2, Cmd::Subscribe, 3001, 1, 22, {});
    h.send(c3, Cmd::Unsubscribe, 3001, 1, 23, {});

    ASSERT_TRUE(h.waitUntil([&] { return h.regs.size() == 2 && h.clientConnected.size() == 3; }, 3000));
    EXPECT_EQ(h.gw.sessionCount(), 5);
    EXPECT_NE(h.gw.deviceSession(3001), nullptr);
    EXPECT_NE(h.gw.deviceSession(3002), nullptr);
    EXPECT_EQ(h.gw.clientSessions().size(), 3);
}

// TC-INT-GW-005：设备命令码定型为 Device
TEST(Gateway, DeviceCommandCodesClassifiedAsDevice)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::Heartbeat, 3001, 1, 9, serializeHeartbeat(makeDevice(3001, 1, 15)));

    ASSERT_TRUE(h.waitUntil([&] { return !h.hbs.empty(); }, 3000));
    EXPECT_NE(h.gw.deviceSession(3001), nullptr);
}

// TC-INT-GW-006：客户端命令码定型为 Client
TEST(Gateway, ClientCommandCodesClassifiedAsClient)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::Subscribe, 3001, 1, 22, {});

    ASSERT_TRUE(h.waitUntil([&] { return !h.clientConnected.empty(); }, 3000));
    EXPECT_EQ(h.gw.clientSessions().size(), 1);
}

// TC-INT-GW-007：未识别命令码保持 Unknown，不产生业务信号
TEST(Gateway, UnknownCommandCodeStaysUnknown)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, static_cast<Cmd>(0x0999), 3001, 1, 1, {});

    QTest::qWait(300);
    EXPECT_TRUE(h.regs.empty());
    EXPECT_TRUE(h.hbs.empty());
    EXPECT_TRUE(h.frames.empty());
    EXPECT_TRUE(h.segs.empty());
    EXPECT_TRUE(h.alerts.empty());
    EXPECT_TRUE(h.subs.empty());
    EXPECT_EQ(h.gw.sessionCount(), 0);
}

// TC-INT-GW-008：注册帧分发并绑定设备号
TEST(Gateway, RegisterFrameDispatchedAndBound)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 5, serializeDevice(makeDevice(3001, 1, 15)));

    ASSERT_TRUE(h.waitUntil([&] { return !h.regs.empty(); }, 3000));
    ASSERT_EQ(h.regs.size(), 1u);
    EXPECT_EQ(h.regs[0].s, h.gw.deviceSession(3001));
    EXPECT_EQ(h.regs[0].d.deviceId, 3001u);
    EXPECT_EQ(h.regs[0].d.fps, 15u);
}

// TC-INT-GW-009：心跳帧分发
TEST(Gateway, HeartbeatFrameDispatched)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.regs.empty(); }, 3000));

    h.send(s, Cmd::Heartbeat, 3001, 1, 9, serializeHeartbeat(makeDevice(3001, 1, 12)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.hbs.empty(); }, 3000));
    ASSERT_EQ(h.hbs.size(), 1u);
    EXPECT_EQ(h.hbs[0].deviceId, 3001u);
    EXPECT_EQ(h.hbs[0].d.fps, 12u);
}

// TC-INT-GW-010：帧上报分发
TEST(Gateway, FrameReportDispatched)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.regs.empty(); }, 3000));

    const auto payload = serializeFramePayload(1734153600123ull, 7, jpegBytes(16, 0xAB).data(), 16);
    h.send(s, Cmd::FrameReport, 3001, 1, 8, payload);

    ASSERT_TRUE(h.waitUntil([&] { return !h.frames.empty(); }, 3000));
    ASSERT_EQ(h.frames.size(), 1u);
    EXPECT_EQ(h.frames[0].deviceId, 3001u);
    EXPECT_EQ(h.frames[0].channel, 1u);
    EXPECT_EQ(h.frames[0].ts, 1734153600123ll);
    EXPECT_EQ(h.frames[0].frameSeq, 7u);
    EXPECT_EQ(h.frames[0].jpeg.size(), 16);
}

// TC-INT-GW-011：片段上报分发
TEST(Gateway, SegmentReportDispatched)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.regs.empty(); }, 3000));

    h.send(s, Cmd::SegmentReport, 3001, 1, 3, serializeRecord(makeRecord(7, 3001)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.segs.empty(); }, 3000));
    ASSERT_EQ(h.segs.size(), 1u);
    EXPECT_EQ(h.segs[0].r.recordId, 7u);
    EXPECT_EQ(h.segs[0].r.frameCount, 30u);
}

// TC-INT-GW-012：告警上报分发
TEST(Gateway, AlertReportDispatched)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.regs.empty(); }, 3000));

    h.send(s, Cmd::AlertReport, 3001, 1, 4, serializeAlert(makeAlert(9, 3001)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.alerts.empty(); }, 3000));
    ASSERT_EQ(h.alerts.size(), 1u);
    EXPECT_EQ(h.alerts[0].a.alarmId, 9u);
    EXPECT_EQ(h.alerts[0].a.deviceId, 3001u);
}

// TC-INT-GW-013：坏载荷帧丢弃，不发业务信号
TEST(Gateway, CorruptPayloadFrameDropped)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.regs.empty(); }, 3000));

    // 长度不足、越界的非法帧载荷。
    const std::vector<std::uint8_t> bad{0x01, 0x02};
    h.send(s, Cmd::FrameReport, 3001, 1, 8, bad);
    QTest::qWait(300);
    EXPECT_TRUE(h.frames.empty());
    EXPECT_TRUE(h.segs.empty());
    EXPECT_TRUE(h.alerts.empty());
}

// TC-INT-GW-014：目录查询分发
TEST(Gateway, DeviceListQueryDispatched)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceListQuery, 0, 0, 21, {});

    ASSERT_TRUE(h.waitUntil([&] { return !h.listQueries.empty(); }, 3000));
    ASSERT_EQ(h.listQueries.size(), 1u);
    EXPECT_EQ(h.listQueries[0].seq, 21u);
}

// TC-INT-GW-015：订阅请求分发
TEST(Gateway, SubscribeRequestDispatched)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::Subscribe, 3001, 1, 22, {});

    ASSERT_TRUE(h.waitUntil([&] { return !h.subs.empty(); }, 3000));
    ASSERT_EQ(h.subs.size(), 1u);
    EXPECT_EQ(h.subs[0].deviceId, 3001u);
    EXPECT_EQ(h.subs[0].channel, 1u);
    EXPECT_EQ(h.subs[0].seq, 22u);
}

// TC-INT-GW-016：退订请求分发
TEST(Gateway, UnsubscribeRequestDispatched)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::Unsubscribe, 3001, 1, 23, {});

    ASSERT_TRUE(h.waitUntil([&] { return !h.unsubs.empty(); }, 3000));
    ASSERT_EQ(h.unsubs.size(), 1u);
    EXPECT_EQ(h.unsubs[0].deviceId, 3001u);
    EXPECT_EQ(h.unsubs[0].seq, 23u);
}

// TC-INT-GW-017：回放请求分发，解析出设备 / 通道 / 起止时间
TEST(Gateway, PlaybackQueryDispatched)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::PlaybackQuery, 3001, 1, 24,
          serializePlaybackQuery(3001, 1, 1734150000000ull, 1734150060000ull));

    ASSERT_TRUE(h.waitUntil([&] { return !h.plays.empty(); }, 3000));
    ASSERT_EQ(h.plays.size(), 1u);
    EXPECT_EQ(h.plays[0].deviceId, 3001u);
    EXPECT_EQ(h.plays[0].channel, 1u);
    EXPECT_EQ(h.plays[0].startTs, 1734150000000ll);
    EXPECT_EQ(h.plays[0].endTs, 1734150060000ll);
    EXPECT_EQ(h.plays[0].seq, 24u);
}

// TC-INT-GW-018：告警确认分发，载荷解析出真实 alarmId
TEST(Gateway, AlertAckDispatched)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::AlertAck, 3001, 1, 25,
           serializeAlertAck(7, static_cast<std::uint8_t>(AlertStatus::Acked)));

    ASSERT_TRUE(h.waitUntil([&] { return !h.acks.empty(); }, 3000));
    ASSERT_EQ(h.acks.size(), 1u);
    EXPECT_EQ(h.acks[0].alarmId, 7u);
    EXPECT_EQ(h.acks[0].seq, 25u);
}

// TC-INT-GW-019：配置申请分发
TEST(Gateway, ConfigApplyDispatched)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::ConfigApply, 3001, 1, 26, serializeConfig(makeConfig(3001)));

    ASSERT_TRUE(h.waitUntil([&] { return !h.cfgs.empty(); }, 3000));
    ASSERT_EQ(h.cfgs.size(), 1u);
    EXPECT_EQ(h.cfgs[0].deviceId, 3001u);
    EXPECT_EQ(h.cfgs[0].c.fps, 15u);
    EXPECT_EQ(h.cfgs[0].c.enabled, 1u);
    EXPECT_EQ(h.cfgs[0].seq, 26u);
}

// TC-INT-GW-020：多设备交替上报互不串号
TEST(Gateway, MultiDeviceAlternatingFramesNoCross)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* a = h.connectClient();
    QTcpSocket* b = h.connectClient();
    h.send(a, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    h.send(b, Cmd::DeviceRegister, 3002, 1, 2, serializeDevice(makeDevice(3002, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return h.regs.size() == 2; }, 3000));

    Session* sa = h.gw.deviceSession(3001);
    Session* sb = h.gw.deviceSession(3002);
    ASSERT_NE(sa, nullptr);
    ASSERT_NE(sb, nullptr);

    for (quint32 i = 0; i < 2; ++i) {
        h.send(a, Cmd::Heartbeat, 3001, 1, 10 + i, serializeHeartbeat(makeDevice(3001, 1, 15)));
        h.send(b, Cmd::Heartbeat, 3002, 1, 20 + i, serializeHeartbeat(makeDevice(3002, 1, 15)));
    }
    ASSERT_TRUE(h.waitUntil([&] { return h.hbs.size() == 4; }, 3000));

    for (const auto& rec : h.hbs) {
        if (rec.deviceId == 3001u) {
            EXPECT_EQ(rec.s, sa);
        } else {
            EXPECT_EQ(rec.deviceId, 3002u);
            EXPECT_EQ(rec.s, sb);
        }
    }
}

// TC-INT-GW-021：定向下行命中在线设备，未注册返回 false
TEST(Gateway, SendToDeviceDirectedDownstream)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.regs.empty(); }, 3000));

    FrameReassembler down;
    std::vector<DecodedFrame> downFrames;
    QObject::connect(s, &QTcpSocket::readyRead, &h, [&] {
        const QByteArray data = s->readAll();
        down.feed(reinterpret_cast<const std::uint8_t*>(data.constData()),
                  static_cast<std::size_t>(data.size()));
        DecodedFrame f;
        while (down.pollFrame(f)) {
            downFrames.push_back(f);
        }
    });

    const auto cfgPayload = serializeConfig(makeConfig(3001));
    const bool ok = h.gw.sendToDevice(3001, Cmd::CmdPush, 1, 1, cfgPayload);
    EXPECT_TRUE(ok);
    ASSERT_TRUE(h.waitUntil([&] { return !downFrames.empty(); }, 3000));
    ASSERT_EQ(downFrames.size(), 1u);
    EXPECT_EQ(downFrames[0].cmd, static_cast<std::uint16_t>(Cmd::CmdPush));
    EXPECT_EQ(downFrames[0].deviceId, 3001u);

    EXPECT_FALSE(h.gw.sendToDevice(3099, Cmd::CmdPush, 1, 1, {}));
}

// TC-INT-GW-022：设备异常断开清理并发离线信号
TEST(Gateway, DeviceDisconnectedCleanedUp)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    ASSERT_TRUE(h.waitUntil([&] { return !h.regs.empty(); }, 3000));
    Session* sa = h.gw.deviceSession(3001);

    s->close();
    ASSERT_TRUE(h.waitUntil([&] { return !h.offlines.empty() && !h.closed.empty(); }, 3000));
    EXPECT_EQ(h.offlines[0].deviceId, 3001u);
    EXPECT_EQ(h.offlines[0].reason, 2u); // 2 异常断开
    EXPECT_EQ(h.gw.deviceSession(3001), nullptr);
    EXPECT_TRUE(std::find(h.closed.begin(), h.closed.end(), sa) != h.closed.end());
}

// TC-INT-GW-023：客户端断开清理
TEST(Gateway, ClientDisconnectedCleanedUp)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* s = h.connectClient();
    h.send(s, Cmd::DeviceListQuery, 0, 0, 21, {});
    ASSERT_TRUE(h.waitUntil([&] { return !h.clientConnected.empty(); }, 3000));

    s->close();
    ASSERT_TRUE(h.waitUntil([&] { return !h.clientDisconnected.empty() && !h.closed.empty(); }, 3000));
    EXPECT_EQ(h.gw.clientSessions().size(), 0);
}

// TC-INT-GW-024：活跃设备 / 客户端不被超时扫描误踢
TEST(Gateway, ActiveSessionsNotEvicted)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d = h.connectClient();
    QTcpSocket* c = h.connectClient();
    h.send(d, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    h.send(c, Cmd::DeviceListQuery, 0, 0, 21, {});
    ASSERT_TRUE(h.waitUntil([&] { return !h.regs.empty() && !h.clientConnected.empty(); }, 3000));

    const int before = h.gw.sessionCount();
    // 等待超过一个扫描周期（HEARTBEAT_INTERVAL_MS=5000），未达 15s 超时阈值。
    QTest::qWait(static_cast<int>(monitor::HEARTBEAT_INTERVAL_MS) + 600);
    EXPECT_TRUE(h.offlines.empty());
    EXPECT_EQ(h.gw.sessionCount(), before);
}

// TC-INT-GW-025：停止网关关闭全部会话并清空索引
TEST(Gateway, StopClosesAllSessions)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d1 = h.connectClient();
    QTcpSocket* d2 = h.connectClient();
    QTcpSocket* c1 = h.connectClient();
    QTcpSocket* c2 = h.connectClient();
    h.send(d1, Cmd::DeviceRegister, 3001, 1, 1, serializeDevice(makeDevice(3001, 1, 15)));
    h.send(d2, Cmd::DeviceRegister, 3002, 1, 2, serializeDevice(makeDevice(3002, 1, 15)));
    h.send(c1, Cmd::DeviceListQuery, 0, 0, 21, {});
    h.send(c2, Cmd::Subscribe, 3001, 1, 22, {});
    ASSERT_TRUE(h.waitUntil([&] { return h.regs.size() == 2 && h.clientConnected.size() == 2; }, 3000));

    h.gw.stop();
    EXPECT_EQ(h.gw.sessionCount(), 0);
    EXPECT_TRUE(h.gw.clientSessions().isEmpty());
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_gateway.moc"
