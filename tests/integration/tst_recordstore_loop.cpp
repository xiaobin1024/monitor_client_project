// TC-INT-RS：RecordStore 信号承接与回放检索回环集成测试
//
// 进程内起 Gateway（内部 QTcpServer，监听 127.0.0.1:0），Gateway 业务信号接线到
// RecordStore 槽；用 QTcpSocket 主动连接模拟采集端 / 客户端，按角色组帧写入。
// 覆盖片段上报入索引、多片段索引齐全、回放查询触发检索、隔离、帧本体回读、回放不下发
// 分段帧、未知设备为空。不连真实对端、不弹界面。库 / 帧目录用 QTemporaryDir 隔离。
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
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include "platform/gateway.h"
#include "platform/recordstore.h"
#include "platform/session.h"
#include "monitor/CommandCode.h"
#include "monitor/FrameCodec.h"
#include "monitor/MessageTypes.h"
#include "monitor/PayloadCodec.h"

using namespace monitor;
using platform::Gateway;
using platform::RecordStore;
using platform::Session;

namespace {

struct RespFrame {
    Cmd cmd = Cmd::PlaybackSegment;
    quint32 deviceId = 0;
    quint32 seq = 0;
    std::vector<std::uint8_t> payload;
};

struct Receiver {
    FrameReassembler reassembler;
    std::vector<RespFrame> frames;
};

// 统计收到的回放分片片内帧总数。
int countSegmentFrames(const Receiver* r)
{
    int total = 0;
    for (const auto& rf : r->frames) {
        if (rf.cmd != Cmd::PlaybackSegment) {
            continue;
        }
        Reader reader(rf.payload.data(), rf.payload.size());
        PlaybackSegmentPayload seg;
        if (parsePlaybackSegment(reader, seg)) {
            total += static_cast<int>(seg.frames.size());
        }
    }
    return total;
}

// 统计收到的空段数量（recordId=0、片内帧数 0，表示该时间段无录像）。
int countEmptySegments(const Receiver* r)
{
    int n = 0;
    for (const auto& rf : r->frames) {
        if (rf.cmd != Cmd::PlaybackSegment) {
            continue;
        }
        Reader reader(rf.payload.data(), rf.payload.size());
        PlaybackSegmentPayload seg;
        if (parsePlaybackSegment(reader, seg) && seg.recordId == 0 && seg.frames.empty()) {
            ++n;
        }
    }
    return n;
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

QVector<QByteArray> makeFrames(int n)
{
    QVector<QByteArray> v;
    for (int i = 0; i < n; ++i) {
        v.push_back(QByteArray(4, static_cast<char>(i)));
    }
    return v;
}

// 测试脚手架：持有 Gateway 与 RecordStore，信号接线到存储槽；为每条连接挂帧接收器。
class H : public QObject {
    Q_OBJECT
public:
    QTemporaryDir dir;
    Gateway gw;
    RecordStore store;
    QHash<QTcpSocket*, Receiver*> recv;
    std::vector<QTcpSocket*> conns;
    bool playbackCalled = false;

    explicit H(QObject* parent = nullptr)
        : QObject(parent), gw(this), store(&gw, this)
    {
        store.init(QDir(dir.path()).filePath("rec.db"), QDir(dir.path()).filePath("frames"));

        connect(&gw, &Gateway::deviceSegmentReported, &store, &RecordStore::onSegmentReported);
        connect(&gw, &Gateway::playbackQueryReceived, this,
                [&](Session* s, quint32 id, quint8 ch, qint64 a, qint64 b, quint32 seq) {
                    playbackCalled = true;
                    store.onPlaybackQueryReceived(s, id, ch, a, b, seq);
                });
    }

    ~H() override
    {
        for (auto* r : recv) {
            delete r;
        }
        recv.clear();
        store.close();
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
                rf.payload = f.payload;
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

} // namespace

// TC-INT-RS-001：片段上报入索引，字段与上报帧一致
TEST(RecordStoreLoop, SegmentReportedIndexed)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d = h.connectClient();

    const Record r = makeRecord(1, 3001, 1, 1000, 2000, 3);
    h.send(d, Cmd::SegmentReport, 3001, 1, 1, serializeRecord(r));

    ASSERT_TRUE(h.waitUntil([&] { return !h.store.query(3001, 1, 0, 0).isEmpty(); }, 3000));
    const auto got = h.store.query(3001, 1, 0, 0);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].recordId, 1u);
    EXPECT_EQ(got[0].deviceId, 3001u);
    EXPECT_EQ(got[0].channel, 1u);
    EXPECT_EQ(got[0].startTs, 1000ull);
    EXPECT_EQ(got[0].endTs, 2000ull);
    EXPECT_EQ(got[0].frameCount, 3u);
}

// TC-INT-RS-002：多片段上报索引齐全，无重复条目
TEST(RecordStoreLoop, MultiSegmentIndexed)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d = h.connectClient();

    h.send(d, Cmd::SegmentReport, 3001, 1, 1, serializeRecord(makeRecord(1, 3001, 1, 1000, 2000, 3)));
    h.send(d, Cmd::SegmentReport, 3001, 1, 2, serializeRecord(makeRecord(2, 3001, 1, 3000, 4000, 2)));
    h.send(d, Cmd::SegmentReport, 3001, 1, 3, serializeRecord(makeRecord(3, 3001, 1, 5000, 6000, 4)));

    ASSERT_TRUE(h.waitUntil([&] { return h.store.query(3001, 1, 0, 0).size() == 3; }, 3000));
    EXPECT_EQ(h.store.query(3001, 1, 0, 0).size(), 3);
}

// TC-INT-RS-003：回放查询触发检索，命中片段后分片下发 PlaybackSegment
TEST(RecordStoreLoop, PlaybackQueryTriggersRetrieval)
{
    H h;
    ASSERT_TRUE(h.listen());
    ASSERT_TRUE(h.store.saveSegment(makeRecord(1, 3001, 1, 1000, 2000, 2), makeFrames(2)));
    ASSERT_TRUE(h.store.saveSegment(makeRecord(2, 3001, 1, 3000, 4000, 1), makeFrames(1)));

    QTcpSocket* c = h.connectClient();
    h.send(c, Cmd::PlaybackQuery, 3001, 1, 31, serializePlaybackQuery(3001, 1, 1000, 4000));

    ASSERT_TRUE(h.waitUntil([&] { return countSegmentFrames(h.recv[c]) == 3; }, 3000));
    EXPECT_EQ(h.store.query(3001, 1, 0, 0).size(), 2);
}

// TC-INT-RS-004：空库回放查询回一条空段（recordId=0、片内帧数 0），不崩溃
TEST(RecordStoreLoop, PlaybackQueryEmptyStore)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* c = h.connectClient();
    h.send(c, Cmd::PlaybackQuery, 3001, 1, 32, serializePlaybackQuery(3001, 1, 0, 0));

    ASSERT_TRUE(h.waitUntil([&] { return countEmptySegments(h.recv[c]) == 1; }, 3000));
    EXPECT_TRUE(h.store.query(3001, 1, 0, 0).isEmpty());
}

// TC-INT-RS-005：跨设备 / 通道回放隔离
TEST(RecordStoreLoop, QueryIsolatedAcrossDeviceChannel)
{
    H h;
    ASSERT_TRUE(h.listen());
    QTcpSocket* d = h.connectClient();
    h.send(d, Cmd::SegmentReport, 3001, 1, 1, serializeRecord(makeRecord(1, 3001, 1, 1000, 2000, 1)));
    h.send(d, Cmd::SegmentReport, 3002, 1, 2, serializeRecord(makeRecord(2, 3002, 1, 1000, 2000, 1)));

    ASSERT_TRUE(h.waitUntil([&] { return h.store.query(3002, 1, 0, 0).size() == 1; }, 3000));
    EXPECT_EQ(h.store.query(3001, 1, 0, 0).size(), 1);
    EXPECT_EQ(h.store.query(3002, 1, 0, 0).size(), 1);
    EXPECT_EQ(h.store.query(3001, 1, 0, 0)[0].recordId, 1u);
}

// TC-INT-RS-006：上报片段帧本体集成回读一致
TEST(RecordStoreLoop, FramesReadBackThroughStore)
{
    H h;
    ASSERT_TRUE(h.listen());
    ASSERT_TRUE(h.store.saveSegment(makeRecord(1, 3001, 1, 1000, 2000, 3), makeFrames(3)));

    const auto indexed = h.store.query(3001, 1, 0, 0);
    ASSERT_EQ(indexed.size(), 1);
    const auto back = h.store.loadFrames(indexed[0]);
    ASSERT_EQ(back.size(), 3);
    EXPECT_EQ(back[0], QByteArray(4, '\0'));
    EXPECT_EQ(back[1], QByteArray(4, '\1'));
    EXPECT_EQ(back[2], QByteArray(4, '\2'));
}

// TC-INT-RS-007：回放查询命中片段后下发 PlaybackSegment 分片，片内帧与落盘一致
TEST(RecordStoreLoop, SegmentDispatchedOnPlaybackQuery)
{
    H h;
    ASSERT_TRUE(h.listen());
    ASSERT_TRUE(h.store.saveSegment(makeRecord(1, 3001, 1, 1000, 2000, 2), makeFrames(2)));

    QTcpSocket* c = h.connectClient();
    h.send(c, Cmd::PlaybackQuery, 3001, 1, 33, serializePlaybackQuery(3001, 1, 0, 0));

    ASSERT_TRUE(h.waitUntil([&] { return countSegmentFrames(h.recv[c]) == 2; }, 3000));
}

// TC-INT-RS-008：未知设备 / 通道回放查询为空
TEST(RecordStoreLoop, QueryUnknownDeviceEmpty)
{
    H h;
    ASSERT_TRUE(h.listen());
    ASSERT_TRUE(h.store.saveSegment(makeRecord(1, 3001, 1, 1000, 2000, 1), makeFrames(1)));
    EXPECT_TRUE(h.store.query(9999, 1, 0, 0).isEmpty());
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

#include "tst_recordstore_loop.moc"
