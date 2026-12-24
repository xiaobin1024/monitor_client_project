// TC-UT-CC：ConfigCenter 纯内存配对表操作单元测试
//
// 不启网络、不弹界面；直接构造 ConfigCenter（Gateway 指针传空，下发动作跳过），
// 覆盖登记分配 seq、序号自增去重、ACK 成功 / 失败出队、ACK 不存在空操作、
// 离线按设备摘除、未到超时不重发、到点未超上限重发保留、超上限判定失败与信号触发、
// 重发间隔 / 上限可配置。超时推进由直调 tickRetry() 驱动，不依赖事件循环真实等待。
#include <gtest/gtest.h>

#include <QObject>
#include <QThread>

#include "platform/configcenter.h"
#include "monitor/MessageTypes.h"
#include "monitor/ProtocolDefs.h"

using namespace monitor;
using platform::ConfigCenter;

namespace {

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

} // namespace

// TC-UT-CC-001：申请登记配对条目，seq>0，表内配置字段一致
TEST(ConfigCenter, ApplyRegistersEntry)
{
    ConfigCenter cc(nullptr);

    const quint32 seq = cc.applyConfig(nullptr, 0, 3001, makeConfig(3001, 1));
    ASSERT_GT(seq, 0u);
    EXPECT_EQ(cc.pendingCount(0), 1);
    EXPECT_EQ(cc.pendingCount(3001), 1);

    Config got;
    ASSERT_TRUE(cc.getPending(seq, got));
    EXPECT_EQ(got.deviceId, 3001u);
    EXPECT_EQ(got.channel, 1u);
    EXPECT_EQ(got.fps, 15u);
    EXPECT_EQ(got.threshold, 80u);
    EXPECT_EQ(got.enabled, 1u);
}

// TC-UT-CC-002：连续申请 seq 自增互不重复
TEST(ConfigCenter, SeqUniqueAndIncremental)
{
    ConfigCenter cc(nullptr);
    const quint32 s1 = cc.applyConfig(nullptr, 0, 3001, makeConfig(3001, 1));
    const quint32 s2 = cc.applyConfig(nullptr, 0, 3001, makeConfig(3001, 2));
    const quint32 s3 = cc.applyConfig(nullptr, 0, 3002, makeConfig(3002, 1));

    EXPECT_NE(s1, s2);
    EXPECT_NE(s2, s3);
    EXPECT_NE(s1, s3);
    ASSERT_EQ(cc.pendingCount(0), 3);
}

// TC-UT-CC-003：ACK 成功出队并上报成功
TEST(ConfigCenter, AckOkDequeuesAndReportsSuccess)
{
    ConfigCenter cc(nullptr);
    quint32 appliedDev = 0;
    bool appliedOk = false;
    QObject::connect(&cc, &ConfigCenter::configApplied, &cc,
                     [&](quint32 d, bool ok) { appliedDev = d; appliedOk = ok; });

    const quint32 seq = cc.applyConfig(nullptr, 0, 3001, makeConfig(3001, 1));
    cc.onAck(seq, static_cast<std::uint8_t>(ResultCode::Ok));

    EXPECT_TRUE(appliedOk);
    EXPECT_EQ(appliedDev, 3001u);
    EXPECT_EQ(cc.pendingCount(0), 0);
}

// TC-UT-CC-004：ACK 失败码出队并上报失败
TEST(ConfigCenter, AckFailDequeuesAndReportsFailure)
{
    ConfigCenter cc(nullptr);
    quint32 appliedDev = 0;
    bool appliedOk = true;
    QObject::connect(&cc, &ConfigCenter::configApplied, &cc,
                     [&](quint32 d, bool ok) { appliedDev = d; appliedOk = ok; });

    const quint32 seq = cc.applyConfig(nullptr, 0, 3001, makeConfig(3001, 1));
    cc.onAck(seq, static_cast<std::uint8_t>(ResultCode::NoDevice));

    EXPECT_FALSE(appliedOk);
    EXPECT_EQ(appliedDev, 3001u);
    EXPECT_EQ(cc.pendingCount(0), 0);
}

// TC-UT-CC-005：ACK 不存在 seq 为空操作，不创建条目
TEST(ConfigCenter, AckMissingIsNoop)
{
    ConfigCenter cc(nullptr);
    cc.onAck(99999, static_cast<std::uint8_t>(ResultCode::Ok));
    EXPECT_EQ(cc.pendingCount(0), 0);
}

// TC-UT-CC-006：离线摘除本设备条目，其他设备保留
TEST(ConfigCenter, OfflineRemovesDeviceKeepsOthers)
{
    ConfigCenter cc(nullptr);
    cc.applyConfig(nullptr, 0, 3001, makeConfig(3001, 1));
    cc.applyConfig(nullptr, 0, 3001, makeConfig(3001, 2));
    cc.applyConfig(nullptr, 0, 3002, makeConfig(3002, 1));

    cc.onDeviceOffline(3001, 2);
    EXPECT_EQ(cc.pendingCount(3001), 0);
    EXPECT_EQ(cc.pendingCount(3002), 1);
    EXPECT_EQ(cc.pendingCount(0), 1);
}

// TC-UT-CC-007：未到超时点扫描不重发，条目保留
TEST(ConfigCenter, NotDueNoRetry)
{
    ConfigCenter cc(nullptr);
    cc.setTimeout(60000);
    cc.applyConfig(nullptr, 0, 3001, makeConfig(3001, 1));

    cc.tickRetry();
    EXPECT_EQ(cc.pendingCount(0), 1);
}

// TC-UT-CC-008：到点且未超上限重发一次，条目仍在配对表
TEST(ConfigCenter, DueRetriesKeepsEntry)
{
    ConfigCenter cc(nullptr);
    cc.setTimeout(1);
    cc.setMaxRetries(3);
    const quint32 seq = cc.applyConfig(nullptr, 0, 3001, makeConfig(3001, 1));
    QThread::msleep(2);

    cc.tickRetry();
    EXPECT_EQ(cc.pendingCount(0), 1);
    Config got;
    ASSERT_TRUE(cc.getPending(seq, got));
}

// TC-UT-CC-009：重发达上限判定失败，出队并触发 configTimeout + configApplied(false)
TEST(ConfigCenter, ExpiredTimesOutAndFails)
{
    ConfigCenter cc(nullptr);
    cc.setTimeout(1);
    cc.setMaxRetries(0); // 不允许重发，首次下发后超时即判定失败

    int appliedCount = 0;
    bool appliedOk = true;
    int timeoutCount = 0;
    QObject::connect(&cc, &ConfigCenter::configApplied, &cc,
                     [&](quint32, bool ok) { ++appliedCount; appliedOk = ok; });
    QObject::connect(&cc, &ConfigCenter::configTimeout, &cc,
                     [&](quint32, const Config&) { ++timeoutCount; });

    cc.applyConfig(nullptr, 0, 3001, makeConfig(3001, 1));
    QThread::msleep(2);
    cc.tickRetry();

    EXPECT_EQ(cc.pendingCount(0), 0);
    EXPECT_EQ(appliedCount, 1);
    EXPECT_FALSE(appliedOk);
    EXPECT_EQ(timeoutCount, 1);
}

// TC-UT-CC-010：重发间隔 / 上限可配置，缺省构造后可正常登记；非法值被忽略不崩溃
TEST(ConfigCenter, RetryConfigSettable)
{
    ConfigCenter cc(nullptr);
    cc.setTimeout(5);
    cc.setMaxRetries(2);
    cc.setMaxRetries(-1); // 负值被忽略

    const quint32 seq = cc.applyConfig(nullptr, 0, 3001, makeConfig(3001, 1));
    EXPECT_GT(seq, 0u);
    EXPECT_EQ(cc.pendingCount(0), 1);
}
