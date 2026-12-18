// TC-UT-AC：AlertCenter 纯内存表操作单元测试
//
// 不启网络、不弹界面；直接构造 AlertCenter（Gateway 指针传空，表方法不触发实际下发），
// 覆盖入库分配 ID、自增去重、待确认 → 已确认、清除移除、单条 / 列表查询、按设备过滤、
// 离线按设备清空、超界淘汰最旧与信号触发。
#include <gtest/gtest.h>

#include <QObject>
#include <QVector>

#include "platform/alertcenter.h"
#include "monitor/MessageTypes.h"

using namespace monitor;
using platform::AlertCenter;

namespace {

Alert makeAlert(quint32 deviceId, quint8 channel, AlertType type, AlertLevel level,
                const char* message)
{
    Alert a;
    a.deviceId = deviceId;
    a.channel = channel;
    a.type = type;
    a.level = level;
    a.timestamp = 1734153600123ull;
    a.status = AlertStatus::Pending;
    a.message = message;
    return a;
}

} // namespace

// TC-UT-AC-001：入库分配自增告警 ID，状态 Pending，字段一致；入参 alarmId 被覆盖
TEST(AlertCenter, AddAssignsIdAndPending)
{
    AlertCenter ac(nullptr);
    bool raised = false;
    QObject::connect(&ac, &AlertCenter::alertRaised, &ac, [&](const Alert&) { raised = true; });

    const quint32 id = ac.addAlert(makeAlert(3001, 1, AlertType::OverLimit, AlertLevel::High, "越限"));
    ASSERT_GT(id, 0u);
    EXPECT_TRUE(raised);

    const Alert got = ac.get(id);
    EXPECT_EQ(got.alarmId, id);
    EXPECT_EQ(got.deviceId, 3001u);
    EXPECT_EQ(got.channel, 1u);
    EXPECT_EQ(got.type, AlertType::OverLimit);
    EXPECT_EQ(got.level, AlertLevel::High);
    EXPECT_EQ(got.status, AlertStatus::Pending);
    EXPECT_EQ(got.message, std::string("越限"));
}

// TC-UT-AC-002：多条入库 ID 自增不重复
TEST(AlertCenter, MultipleIdsUniqueAndIncremental)
{
    AlertCenter ac(nullptr);
    const quint32 id1 = ac.addAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, "a"));
    const quint32 id2 = ac.addAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, "b"));
    const quint32 id3 = ac.addAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, "c"));

    EXPECT_NE(id1, id2);
    EXPECT_NE(id2, id3);
    EXPECT_NE(id1, id3);
    ASSERT_EQ(ac.list(0).size(), 3);
}

// TC-UT-AC-003：待确认转已确认
TEST(AlertCenter, ConfirmTransitionsToAcked)
{
    AlertCenter ac(nullptr);
    bool changed = false;
    QObject::connect(&ac, &AlertCenter::alertStateChanged, &ac, [&](const Alert&) { changed = true; });

    const quint32 id = ac.addAlert(makeAlert(3001, 1, AlertType::OverLimit, AlertLevel::Medium, "越限"));
    ac.confirmAlert(id);

    EXPECT_TRUE(changed);
    EXPECT_EQ(ac.get(id).status, AlertStatus::Acked);
}

// TC-UT-AC-004：确认不存在 ID 为空操作，不创建条目
TEST(AlertCenter, ConfirmMissingIsNoop)
{
    AlertCenter ac(nullptr);
    ac.confirmAlert(99999);
    EXPECT_TRUE(ac.list(0).isEmpty());
}

// TC-UT-AC-005：清除告警直接移除，get / list 不再返回
TEST(AlertCenter, ClearRemovesEntry)
{
    AlertCenter ac(nullptr);
    const quint32 id = ac.addAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, "侦测"));
    ac.clearAlert(id);

    const Alert got = ac.get(id);
    EXPECT_EQ(got.deviceId, 0u);
    EXPECT_EQ(ac.list(0).size(), 0);
}

// TC-UT-AC-006：清除不存在 ID 为空操作
TEST(AlertCenter, ClearMissingIsNoop)
{
    AlertCenter ac(nullptr);
    ac.clearAlert(99999);
    EXPECT_TRUE(ac.list(0).isEmpty());
}

// TC-UT-AC-007：查单条不存在返回默认无效值
TEST(AlertCenter, GetMissingReturnsDefault)
{
    AlertCenter ac(nullptr);
    const Alert got = ac.get(99999);
    EXPECT_EQ(got.deviceId, 0u);
}

// TC-UT-AC-008：列表按设备过滤与隔离
TEST(AlertCenter, ListFilterByDeviceIsolated)
{
    AlertCenter ac(nullptr);
    ac.addAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, "a"));
    ac.addAlert(makeAlert(3001, 2, AlertType::Detect, AlertLevel::Low, "b"));
    ac.addAlert(makeAlert(3002, 1, AlertType::Detect, AlertLevel::Low, "c"));

    ASSERT_EQ(ac.list(0).size(), 3);
    const auto d1 = ac.list(3001);
    const auto d2 = ac.list(3002);
    ASSERT_EQ(d1.size(), 2);
    ASSERT_EQ(d2.size(), 1);
    for (const auto& a : d1) {
        EXPECT_EQ(a.deviceId, 3001u);
    }
    EXPECT_EQ(d2.front().deviceId, 3002u);
}

// TC-UT-AC-009：离线按设备清空，其他设备保留，返回移除条数
TEST(AlertCenter, RemoveByDeviceKeepsOthers)
{
    AlertCenter ac(nullptr);
    ac.addAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, "a"));
    ac.addAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, "b"));
    ac.addAlert(makeAlert(3002, 1, AlertType::Detect, AlertLevel::Low, "c"));

    EXPECT_EQ(ac.removeByDevice(3001), 2);
    EXPECT_TRUE(ac.list(3001).isEmpty());
    ASSERT_EQ(ac.list(3002).size(), 1);
    EXPECT_EQ(ac.list(3002).front().deviceId, 3002u);
}

// TC-UT-AC-010：超界淘汰最旧，表内条数等于上限
TEST(AlertCenter, EvictOldestAtCapacity)
{
    AlertCenter ac(nullptr);
    quint32 firstId = 0;
    for (int i = 0; i < AlertCenter::kMaxAlerts + 1; ++i) {
        const quint32 id = ac.addAlert(makeAlert(3001, 1, AlertType::Detect, AlertLevel::Low, "x"));
        if (i == 0) {
            firstId = id;
        }
    }

    EXPECT_EQ(ac.list(0).size(), AlertCenter::kMaxAlerts);
    // 最先入库的条目已被淘汰
    EXPECT_EQ(ac.get(firstId).deviceId, 0u);
}
