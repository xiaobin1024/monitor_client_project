// TC-UT-RS：RecordStore 存储与检索单元测试
//
// 不启网络、不弹界面；用 QTemporaryDir 隔离库文件与帧目录，直接构造 RecordStore
// （不接 Gateway 指针，不触发下行）。覆盖建库建表、落片段写索引、帧本体落盘与按序读回、
// 时间段相交检索、设备 + 通道隔离、不相交 / 不存在为空、未初始化安全失败、帧文件缺失容错。
#include <gtest/gtest.h>

#include <QByteArray>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QVector>

#include "platform/recordstore.h"
#include "monitor/MessageTypes.h"

using namespace monitor;
using platform::RecordStore;

namespace {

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

} // namespace

// TC-UT-RS-001：init 建库建表成功，close 后资源释放不崩溃
TEST(RecordStore, InitCreatesDbAndDir)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());

    RecordStore store(nullptr);
    const QString dbPath = QDir(dir.path()).filePath("rec.db");
    const QString frameDir = QDir(dir.path()).filePath("frames");

    EXPECT_TRUE(store.init(dbPath, frameDir));
    EXPECT_TRUE(QFileInfo::exists(dbPath));
    EXPECT_TRUE(QFileInfo::exists(frameDir));

    store.close();
    EXPECT_FALSE(store.query(3001, 1, 0, 0).size() != 0);
}

// TC-UT-RS-002：落片段写索引，字段与回读一致
TEST(RecordStore, SaveSegmentWritesIndex)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    Record r = makeRecord(1, 3001, 1, 1000, 2000, 3);
    EXPECT_TRUE(store.saveSegment(r, makeFrames(3)));

    const auto got = store.query(3001, 1, 0, 0);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].recordId, 1u);
    EXPECT_EQ(got[0].deviceId, 3001u);
    EXPECT_EQ(got[0].channel, 1u);
    EXPECT_EQ(got[0].startTs, 1000ull);
    EXPECT_EQ(got[0].endTs, 2000ull);
    EXPECT_EQ(got[0].frameCount, 3u);
}

// TC-UT-RS-003：帧本体落盘并按序读回，字节一致
TEST(RecordStore, FramesPersistedAndReadBackInOrder)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    Record r = makeRecord(1, 3001, 1, 1000, 2000, 3);
    const auto frames = makeFrames(3);
    ASSERT_TRUE(store.saveSegment(r, frames));

    const auto indexed = store.query(3001, 1, 0, 0);
    ASSERT_EQ(indexed.size(), 1);
    EXPECT_TRUE(QFileInfo::exists(QString::fromStdString(indexed[0].filePath)));

    const auto back = store.loadFrames(indexed[0]);
    ASSERT_EQ(back.size(), 3);
    EXPECT_EQ(back[0], QByteArray(4, '\0'));
    EXPECT_EQ(back[1], QByteArray(4, '\1'));
    EXPECT_EQ(back[2], QByteArray(4, '\2'));
}

// TC-UT-RS-004：时间段相交检索命中重叠片段
TEST(RecordStore, QueryByTimeRangeOverlap)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    ASSERT_TRUE(store.saveSegment(makeRecord(1, 3001, 1, 1000, 2000, 1), makeFrames(1)));
    ASSERT_TRUE(store.saveSegment(makeRecord(2, 3001, 1, 3000, 4000, 1), makeFrames(1)));

    const auto hit = store.query(3001, 1, 1500, 3500);
    ASSERT_EQ(hit.size(), 2);
    EXPECT_EQ(hit[0].recordId, 1u);
    EXPECT_EQ(hit[1].recordId, 2u);
}

// TC-UT-RS-005：设备 + 通道隔离检索不串
TEST(RecordStore, QueryIsolatedByDeviceAndChannel)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    ASSERT_TRUE(store.saveSegment(makeRecord(1, 3001, 1, 1000, 2000, 1), makeFrames(1)));
    ASSERT_TRUE(store.saveSegment(makeRecord(2, 3002, 1, 1000, 2000, 1), makeFrames(1)));
    ASSERT_TRUE(store.saveSegment(makeRecord(3, 3001, 2, 1000, 2000, 1), makeFrames(1)));

    EXPECT_EQ(store.query(3001, 1, 0, 0).size(), 1);
    EXPECT_EQ(store.query(3002, 1, 0, 0).size(), 1);
    EXPECT_EQ(store.query(3001, 2, 0, 0).size(), 1);
    EXPECT_EQ(store.query(3001, 1, 0, 0)[0].recordId, 1u);
}

// TC-UT-RS-006：不相交 / 不存在检索返回空
TEST(RecordStore, QueryNoOverlapOrMissingReturnsEmpty)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    ASSERT_TRUE(store.saveSegment(makeRecord(1, 3001, 1, 1000, 2000, 1), makeFrames(1)));

    EXPECT_TRUE(store.query(3001, 1, 5000, 6000).isEmpty());
    EXPECT_TRUE(store.query(9999, 1, 0, 0).isEmpty());
}

// TC-UT-RS-007：未初始化调用安全失败，不崩溃
TEST(RecordStore, UninitializedSafeFail)
{
    RecordStore store(nullptr); // 未 init

    EXPECT_FALSE(store.saveSegment(makeRecord(1, 3001, 1, 1000, 2000, 1), makeFrames(1)));
    EXPECT_TRUE(store.query(3001, 1, 0, 0).isEmpty());
    EXPECT_TRUE(store.loadFrames(makeRecord(1, 3001, 1, 1000, 2000, 1)).isEmpty());
}

// TC-UT-RS-008：帧文件缺失容错读空，索引仍可查
TEST(RecordStore, MissingFrameFileTolerated)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    ASSERT_TRUE(store.saveSegment(makeRecord(1, 3001, 1, 1000, 2000, 1), makeFrames(2)));
    const auto indexed = store.query(3001, 1, 0, 0);
    ASSERT_EQ(indexed.size(), 1);

    QFile::remove(QString::fromStdString(indexed[0].filePath));
    EXPECT_TRUE(store.loadFrames(indexed[0]).isEmpty());
    EXPECT_EQ(store.query(3001, 1, 0, 0).size(), 1); // 索引仍在库中
}

// 补充观察：空帧列表允许落索引，frameCount=0，loadFrames 返回空
TEST(RecordStore, EmptyFramesAllowed)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    ASSERT_TRUE(store.saveSegment(makeRecord(1, 3001, 1, 1000, 2000, 0), {}));
    const auto got = store.query(3001, 1, 0, 0);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].frameCount, 0u);
    EXPECT_TRUE(store.loadFrames(got[0]).isEmpty());
}

// 补充观察：同 recordId 重复保存按主键覆盖，不产生第二条
TEST(RecordStore, SameRecordIdOverwrites)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    ASSERT_TRUE(store.saveSegment(makeRecord(1, 3001, 1, 1000, 2000, 1), makeFrames(1)));
    ASSERT_TRUE(store.saveSegment(makeRecord(1, 3001, 1, 3000, 4000, 2), makeFrames(2)));

    const auto got = store.query(3001, 1, 0, 0);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].startTs, 3000ull);
    EXPECT_EQ(got[0].endTs, 4000ull);
    EXPECT_EQ(got[0].frameCount, 2u);
}

// TC-UT-RS-009：实时帧累积达帧数兜底即落段，索引与读回帧数一致
TEST(RecordStore, FramesAccumulatedSegmentByCount)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    for (quint32 i = 0; i < 120; ++i) {
        store.onFrameReported(nullptr, 3001, 1, 1000 + i, i,
                              QByteArray(4, static_cast<char>(i % 256)));
    }

    const auto got = store.query(3001, 1, 0, 0);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].frameCount, 120u);
    EXPECT_EQ(store.loadFrames(got[0]).size(), 120);
}

// TC-UT-RS-010：未达阈值的缓冲在设备离线时落成尾段
TEST(RecordStore, PendingFlushedOnDeviceOffline)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    for (quint32 i = 0; i < 3; ++i) {
        store.onFrameReported(nullptr, 3001, 1, 1000 + i, i, QByteArray(4, static_cast<char>(i)));
    }
    EXPECT_TRUE(store.query(3001, 1, 0, 0).isEmpty()); // 未达阈值，暂不落段

    store.onDeviceOffline(3001, 2);
    const auto got = store.query(3001, 1, 0, 0);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].frameCount, 3u);
}

// TC-UT-RS-011：空缓冲离线不产生空片段
TEST(RecordStore, EmptyBufferOfflineNoSegment)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    store.onDeviceOffline(3001, 2);
    EXPECT_TRUE(store.query(3001, 1, 0, 0).isEmpty());
}

// TC-UT-RS-012：帧间隔达时间窗即切段，残余尾段在离线时 flush
TEST(RecordStore, FramesSegmentByTimeWindow)
{
    QTemporaryDir dir;
    RecordStore store(nullptr);
    ASSERT_TRUE(store.init(QDir(dir.path()).filePath("rec.db"),
                           QDir(dir.path()).filePath("frames")));

    store.onFrameReported(nullptr, 3001, 1, 1000, 1, QByteArray(4, '\1'));
    store.onFrameReported(nullptr, 3001, 1, 7000, 2, QByteArray(4, '\2')); // 间隔 6s 触发切段
    store.onDeviceOffline(3001, 2);

    const auto got = store.query(3001, 1, 0, 0);
    ASSERT_EQ(got.size(), 2);
    EXPECT_EQ(got[0].frameCount, 1u);
    EXPECT_EQ(got[1].frameCount, 1u);
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
