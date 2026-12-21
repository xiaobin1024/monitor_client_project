// TC-INT-ASM：平台装配体接线回环集成测试
//
// 被测入口是装配体 PlatformAssembly：构造时内部 wire() 已把 Gateway 信号统一接到
// Registry / Dispatcher / RecordStore / AlertCenter / ConfigCenter 各槽，本测试不再
// 手动 connect。用 QTcpSocket 主动连接模拟采集端 / 客户端，按角色组帧写入，
// 断言各下游模块表内状态与下行帧，验证装配层接线真实生效（而非测试内部自行接线）。
// 覆盖：注册入目录、目录查询应答、订阅实时帧转发、告警入表广播、配置配对下发、
// 片段索引落库、离线一条信号联动目录 / 告警 / 配置三模块。库 / 帧目录用 QTemporaryDir 隔离。
#include <cstdint>
#include <functional>
#include <vector>

#include <gtest/gtest.h>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include "platform/platform_assembly.h"
#include "platform/session.h"
#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/MessageTypes.h"
#include "monitor/PayloadCodec.h"
#include "monitor/ProtocolDefs.h"

using namespace monitor;
using platform::Gateway;
using platform::Session;

namespace {

struct Receiver {
    FrameReassembler            reassembler;
    std::vector<DecodedFrame>    frames;
};

Device makeDevice(quint32 id, quint8 channel);
Alert makeAlert(quint32 deviceId, quint8 channel, AlertType type, AlertLevel level,
                quint64 ts, const char* message);
Config makeConfig(quint32 deviceId, quint8 channel);
Record makeRecord(quint32 id, quint32 dev, quint8 ch, quint64 s, quint64 e, quint32 fc);

// 测试脚手架：持有装配体；为每条连接挂帧接收器。装配接线由装配体内部完成。
class H : public QObject {
    Q_OBJECT
public:
    QTemporaryDir dir;
    platform::PlatformAssembly assembly;
    QHash<QTcpSocket*, Receiver*> recv;
    std::vector<QTcpSocket*> conns;

    explicit H(QObject* parent = nullptr)
        : QObject(parent),
          assembly(QDir(dir.path()).filePath("rec.db"), QDir(dir.path()).filePath("frames"))
    {
    }

    ~H() override
    {
        assembly.stop();
        for (auto* r : recv) {
            delete r;
        }
        recv.clear();
    }

    bool listen() { return assembly.start(QStringLiteral("127.0.0.1"), 0); }

    Gateway& gw() { return assembly.gateway(); }

    QTcpSocket* connectClient()
    {
        auto* sk = new QTcpSocket(this);
        sk->connectToHost(QHostAddress::LocalHost, gw().serverPort());
        sk->waitForConnected(3000);
        conns.push_back(sk);
        arm(sk);
        // 首帧定型为客户端（目录查询），并等待目录应答回到本连接；定型应答清空，
        // 避免污染用例自身查询的 seq / 帧断言。
        send(sk, Cmd::DeviceListQuery, 0, 0, 1, {});
        waitUntil([&] { return lastFrame(sk, Cmd::DeviceListResp) != nullptr; }, 3000);
        recv[sk]->frames.clear();
        return sk;
    }

    QTcpSocket* connectDevice(quint32 id, quint8 channel)
    {
        auto* sk = new QTcpSocket(this);
        sk->connectToHost(QHostAddress::LocalHost, gw().serverPort());
        sk->waitForConnected(3000);
        conns.push_back(sk);
        arm(sk);
        send(sk, Cmd::DeviceRegister, id, channel, 1, serializeDevice(makeDevice(id, channel)));
        waitUntil([&] { return gw().deviceSession(id) != nullptr; }, 3000);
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
                r->frames.push_back(f);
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

    void reportFrame(QTcpSocket* sk, quint32 id, quint8 ch, quint32 frameSeq,
                     const QByteArray& jpeg)
    {
        const auto payload = serializeFramePayload(1734153600123ull + frameSeq, frameSeq,
            reinterpret_cast<const std::uint8_t*>(jpeg.constData()),
            static_cast<std::size_t>(jpeg.size()));
        send(sk, Cmd::FrameReport, id, ch, frameSeq, payload);
    }

    // 取最近一条匹配命令码的下行帧（指针在 waitUntil 之后使用，vector 不再改动）。
    const DecodedFrame* lastFrame(QTcpSocket* sk, Cmd cmd) const
    {
        auto it = recv.constFind(sk);
        if (it == recv.constEnd()) {
            return nullptr;
        }
        for (auto rit = it.value()->frames.rbegin(); rit != it.value()->frames.rend(); ++rit) {
            if (static_cast<Cmd>(rit->cmd) == cmd) {
                return &(*rit);
            }
        }
        return nullptr;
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

Record makeRecord(quint32 id, quint32 dev, quint8 ch, quint64 s, quint64 e, quint32 fc)
{
    Record r;
    r.recordId   = id;
    r.deviceId   = dev;
    r.channel    = ch;
    r.startTs    = s;
    r.endTs      = e;
    r.filePath.clear();
    r.frameCount = fc;
    return r;
}

} // namespace

// TC-INT-ASM-001：设备注册经装配接线进入目录，字段一致
TEST(PlatformAssembly, RegisteredIntoRegistry)
{
    H h;
    ASSERT_TRUE(h.listen());
    h.connectDevice(3001, 1);

    EXPECT_TRUE(h.assembly.registry().exists(3001));
    const Device d = h.assembly.registry().get(3001);
    EXPECT_EQ(d.deviceId, 3001u);
    EXPECT_EQ(d.fps, 15u);
    EXPECT_EQ(d.name, std::string("测试设备"));
}

// TC-INT-ASM-002：客户端目录查询经装配接线收到 DeviceListResp，seq 回填
TEST(PlatformAssembly, ListQueryAnsweredThroughAssembly)
{
    H h;
    ASSERT_TRUE(h.listen());
    h.connectDevice(3001, 1);
    h.connectDevice(3002, 1);
    QTcpSocket* c = h.connectClient();

    h.send(c, Cmd::DeviceListQuery, 0, 0, 21, {});
    ASSERT_TRUE(h.waitUntil([&] { return h.lastFrame(c, Cmd::DeviceListResp) != nullptr; }, 3000));

    const DecodedFrame* f = h.lastFrame(c, Cmd::DeviceListResp);
    EXPECT_EQ(f->seq, 21u);
    Reader reader(f->payload.data(), f->payload.size());
    std::vector<Device> devices;
    ASSERT_TRUE(parseDeviceList(reader, devices));
    EXPECT_EQ(devices.size(), 2);
}

// TC-INT-ASM-003：订阅后实时帧经装配接线只推订阅客户端，载荷帧序号 / 字节一致
TEST(PlatformAssembly, SubscribedFrameDispatchedThroughAssembly)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectDevice(3001, 1);
    QTcpSocket* c = h.connectClient();

    h.send(c, Cmd::Subscribe, 3001, 1, 1, {});
    ASSERT_TRUE(h.waitUntil([&] {
        return h.assembly.dispatcher().subscribers(3001, 1).size() == 1;
    }, 3000));

    h.reportFrame(dev, 3001, 1, 7, QByteArray(16, char(0xAB)));
    ASSERT_TRUE(h.waitUntil([&] { return h.lastFrame(c, Cmd::FrameDispatch) != nullptr; }, 3000));

    const DecodedFrame* f = h.lastFrame(c, Cmd::FrameDispatch);
    Reader reader(f->payload.data(), f->payload.size());
    std::uint64_t ts = 0;
    std::uint32_t frameSeq = 0;
    std::vector<std::uint8_t> jpeg;
    ASSERT_TRUE(parseFramePayload(reader, ts, frameSeq, jpeg));
    EXPECT_EQ(f->deviceId, 3001u);
    EXPECT_EQ(f->channel, 1u);
    EXPECT_EQ(frameSeq, 7u);
    EXPECT_EQ(jpeg.size(), 16);
}

// TC-INT-ASM-004：告警经装配接线入表并广播在线客户端，字段一致
TEST(PlatformAssembly, AlertReportedAndBroadcastThroughAssembly)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectDevice(3001, 1);
    QTcpSocket* c = h.connectClient();

    const Alert alert = makeAlert(3001, 1, AlertType::OverLimit, AlertLevel::High,
                                  1734153600123ull, "越限");
    h.send(dev, Cmd::AlertReport, 3001, 1, 1, serializeAlert(alert));

    ASSERT_TRUE(h.waitUntil([&] { return h.assembly.alertCenter().list(3001).size() == 1; }, 3000));
    ASSERT_TRUE(h.waitUntil([&] { return h.lastFrame(c, Cmd::AlertDispatch) != nullptr; }, 3000));

    const DecodedFrame* f = h.lastFrame(c, Cmd::AlertDispatch);
    Reader reader(f->payload.data(), f->payload.size());
    Alert got;
    ASSERT_TRUE(parseAlert(reader, got));
    EXPECT_EQ(got.deviceId, 3001u);
    EXPECT_EQ(got.channel, 1u);
    EXPECT_EQ(got.status, AlertStatus::Pending);
    EXPECT_EQ(got.message, std::string("越限"));
}

// TC-INT-ASM-005：配置申请经装配接线配对并向采集端下发 CmdPush，载荷一致
TEST(PlatformAssembly, ConfigApplyPushedThroughAssembly)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectDevice(3001, 1);
    QTcpSocket* c = h.connectClient();

    const Config cfg = makeConfig(3001, 1);
    h.send(c, Cmd::ConfigApply, 3001, 1, 1, serializeConfig(cfg));

    ASSERT_TRUE(h.waitUntil([&] {
        return h.assembly.configCenter().pendingCount(3001) == 1;
    }, 3000));
    ASSERT_TRUE(h.waitUntil([&] { return h.lastFrame(dev, Cmd::CmdPush) != nullptr; }, 3000));

    const DecodedFrame* f = h.lastFrame(dev, Cmd::CmdPush);
    Reader reader(f->payload.data(), f->payload.size());
    Config got;
    ASSERT_TRUE(parseConfig(reader, got));
    EXPECT_EQ(got.deviceId, 3001u);
    EXPECT_EQ(got.channel, 1u);
    EXPECT_EQ(got.fps, 15u);
    EXPECT_EQ(got.name, std::string("通道"));
}

// TC-INT-ASM-006：片段上报经装配接线写入索引，时间段可检索
TEST(PlatformAssembly, SegmentReportedIndexedThroughAssembly)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectDevice(3001, 1);

    const Record r = makeRecord(1, 3001, 1, 1000, 2000, 3);
    h.send(dev, Cmd::SegmentReport, 3001, 1, 1, serializeRecord(r));

    ASSERT_TRUE(h.waitUntil([&] {
        return !h.assembly.recordStore().query(3001, 1, 0, 0).isEmpty();
    }, 3000));
    const auto got = h.assembly.recordStore().query(3001, 1, 0, 0);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].recordId, 1u);
    EXPECT_EQ(got[0].deviceId, 3001u);
    EXPECT_EQ(got[0].channel, 1u);
    EXPECT_EQ(got[0].startTs, 1000ull);
    EXPECT_EQ(got[0].endTs, 2000ull);
    EXPECT_EQ(got[0].frameCount, 3u);
}

// TC-INT-ASM-007：设备离线一条 deviceOffline 信号联动目录摘除 / 告警清空 / 配置待配对摘除
TEST(PlatformAssembly, OfflineDrivesThreeModulesThroughAssembly)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* dev = h.connectDevice(3001, 1);
    QTcpSocket* c = h.connectClient();

    h.send(dev, Cmd::AlertReport, 3001, 1, 1,
           serializeAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low,
                                    1734153600123ull, "告警")));
    h.send(c, Cmd::ConfigApply, 3001, 1, 1, serializeConfig(makeConfig(3001, 1)));

    ASSERT_TRUE(h.waitUntil([&] {
        return h.assembly.registry().exists(3001)
            && h.assembly.alertCenter().list(3001).size() == 1
            && h.assembly.configCenter().pendingCount(3001) == 1;
    }, 3000));

    dev->close();

    ASSERT_TRUE(h.waitUntil([&] {
        return !h.assembly.registry().exists(3001)
            && h.assembly.alertCenter().list(3001).isEmpty()
            && h.assembly.configCenter().pendingCount(3001) == 0;
    }, 3000));
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_platform_assembly.moc"
