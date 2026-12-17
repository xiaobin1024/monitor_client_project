// TC-UT-DR：DeviceRegistry 纯内存表操作单元测试
//
// 不启网络、不弹界面；直接构造 DeviceRegistry（不接 Gateway 指针，表方法不触发下发），
// 覆盖新增 / 覆盖更新、移除、单条查询、全量目录拷贝、存在性、在线状态标记与空目录。
#include <gtest/gtest.h>

#include <QVector>

#include "platform/registry.h"
#include "monitor/MessageTypes.h"

using namespace monitor;
using platform::DeviceRegistry;

namespace {

Device makeDevice(quint32 id, quint16 fps, const char* name)
{
    Device d;
    d.deviceId = id;
    d.name = name;
    d.location = "单元测试";
    d.ip = "127.0.0.1";
    d.channel = 1;
    d.status = DeviceStatus::Online;
    d.fps = fps;
    d.sourceType = SourceType::Virtual;
    d.lastHeartbeat = 0;
    d.alarmFlag = 0;
    return d;
}

} // namespace

// TC-UT-DR-001：新增设备可查询，字段一致
TEST(DeviceRegistry, AddAndQuery)
{
    DeviceRegistry reg(nullptr);
    reg.upsert(makeDevice(3001, 15, "测试设备"));

    EXPECT_TRUE(reg.exists(3001));
    EXPECT_EQ(reg.list().size(), 1);
    const Device got = reg.get(3001);
    EXPECT_EQ(got.deviceId, 3001u);
    EXPECT_EQ(got.fps, 15u);
    EXPECT_EQ(got.name, std::string("测试设备"));
}

// TC-UT-DR-002：同号重复 upsert 覆盖不追加
TEST(DeviceRegistry, UpsertSameIdOverwrites)
{
    DeviceRegistry reg(nullptr);
    reg.upsert(makeDevice(3001, 10, "旧设备"));
    reg.upsert(makeDevice(3001, 15, "新设备"));

    ASSERT_EQ(reg.list().size(), 1);
    const Device got = reg.get(3001);
    EXPECT_EQ(got.fps, 15u);
    EXPECT_EQ(got.name, std::string("新设备"));
}

// TC-UT-DR-003：移除指定设备，其余保留
TEST(DeviceRegistry, RemoveSpecified)
{
    DeviceRegistry reg(nullptr);
    reg.upsert(makeDevice(3001, 15, "设备A"));
    reg.upsert(makeDevice(3002, 15, "设备B"));

    reg.remove(3001);

    EXPECT_EQ(reg.list().size(), 1);
    EXPECT_FALSE(reg.exists(3001));
    EXPECT_TRUE(reg.exists(3002));
    EXPECT_EQ(reg.get(3002).name, std::string("设备B"));
}

// TC-UT-DR-004：移除不存在设备为空操作，不创建条目
TEST(DeviceRegistry, RemoveMissingIsNoop)
{
    DeviceRegistry reg(nullptr);
    reg.remove(999);
    EXPECT_TRUE(reg.list().isEmpty());
    EXPECT_FALSE(reg.exists(999));
}

// TC-UT-DR-005：查不存在设备返回 deviceId=0 默认值
TEST(DeviceRegistry, GetMissingReturnsDefault)
{
    DeviceRegistry reg(nullptr);
    const Device got = reg.get(999);
    EXPECT_EQ(got.deviceId, 0u);
    EXPECT_FALSE(reg.exists(999));
}

// TC-UT-DR-006：全量目录为拷贝，改副本不影响内部表
TEST(DeviceRegistry, ListIsCopy)
{
    DeviceRegistry reg(nullptr);
    reg.upsert(makeDevice(3001, 15, "设备A"));
    reg.upsert(makeDevice(3002, 15, "设备B"));

    QVector<Device> copy = reg.list();
    ASSERT_EQ(copy.size(), 2);
    for (auto& d : copy) {
        d.fps = 1; // 改返回副本
    }

    const Device a = reg.get(3001);
    const Device b = reg.get(3002);
    EXPECT_EQ(a.fps, 15u);
    EXPECT_EQ(b.fps, 15u);
    EXPECT_EQ(reg.list().size(), 2);
}

// TC-UT-DR-007：在线状态标记；不存在设备标记为空操作
TEST(DeviceRegistry, MarkOnlineAndNoop)
{
    DeviceRegistry reg(nullptr);
    reg.upsert(makeDevice(3001, 15, "设备A"));

    reg.markOnline(3001, false);
    EXPECT_EQ(reg.get(3001).status, DeviceStatus::Offline);

    reg.markOnline(3001, true);
    EXPECT_EQ(reg.get(3001).status, DeviceStatus::Online);

    reg.markOnline(999, true);
    EXPECT_FALSE(reg.exists(999));
    EXPECT_EQ(reg.list().size(), 1);
}

// TC-UT-DR-008：空目录返回空列表
TEST(DeviceRegistry, EmptyList)
{
    DeviceRegistry reg(nullptr);
    EXPECT_TRUE(reg.list().isEmpty());
    EXPECT_EQ(reg.list().size(), 0);
}
