// TC-UT：DeviceManager 设备表（增删改查 / 心跳 / 告警标志 / 目录拷贝）
#include <cstdint>
#include <string>
#include <gtest/gtest.h>

#include "device_simulator/device_manager.h"
#include "monitor/MessageTypes.h"

using namespace devsim;
using monitor::Device;

namespace {

Device makeDevice(std::uint32_t id, const std::string& name, std::uint16_t fps) {
    Device d;
    d.deviceId   = id;
    d.name       = name;
    d.channel    = 0;
    d.status     = monitor::DeviceStatus::Online;
    d.fps        = fps;
    d.sourceType = monitor::SourceType::Virtual;
    return d;
}

} // namespace

// TC-UT-DM-001：新增设备可查询
TEST(DeviceManager, AddAndQuery) {
    DeviceManager mgr;
    mgr.addDevice(makeDevice(1001, "cam-a", 10));

    EXPECT_TRUE(mgr.contains(1001));
    EXPECT_EQ(mgr.count(), 1u);

    const auto got = mgr.device(1001);
    EXPECT_EQ(got.deviceId, 1001u);
    EXPECT_EQ(got.name, "cam-a");
    EXPECT_EQ(got.fps, 10);
}

// TC-UT-DM-002：重复 deviceId 为覆盖更新，不追加重复条目
TEST(DeviceManager, DuplicateIdUpdatesInPlace) {
    DeviceManager mgr;
    mgr.addDevice(makeDevice(1001, "cam-a", 10));
    mgr.addDevice(makeDevice(1001, "cam-b", 15));

    EXPECT_EQ(mgr.count(), 1u);
    const auto got = mgr.device(1001);
    EXPECT_EQ(got.name, "cam-b");
    EXPECT_EQ(got.fps, 15);
}

// TC-UT-DM-003：移除指定设备，另一条不受影响
TEST(DeviceManager, RemoveDevice) {
    DeviceManager mgr;
    mgr.addDevice(makeDevice(1001, "cam-a", 10));
    mgr.addDevice(makeDevice(1002, "cam-b", 10));

    mgr.removeDevice(1001);

    EXPECT_EQ(mgr.count(), 1u);
    EXPECT_FALSE(mgr.contains(1001));
    EXPECT_TRUE(mgr.contains(1002));
    EXPECT_EQ(mgr.device(1002).name, "cam-b");
}

// TC-UT-DM-004：移除不存在设备为空操作
TEST(DeviceManager, RemoveMissingIsNoOp) {
    DeviceManager mgr;
    mgr.addDevice(makeDevice(1001, "cam-a", 10));

    mgr.removeDevice(999);

    EXPECT_EQ(mgr.count(), 1u);
    EXPECT_TRUE(mgr.contains(1001));
}

// TC-UT-DM-005：刷新心跳时间戳
TEST(DeviceManager, UpdateHeartbeat) {
    DeviceManager mgr;
    mgr.addDevice(makeDevice(1001, "cam-a", 10));

    const std::int64_t ts = 1734153600123LL;
    mgr.updateHeartbeat(1001, ts);

    EXPECT_EQ(mgr.device(1001).lastHeartbeat, static_cast<std::uint64_t>(ts));
}

// TC-UT-DM-006：告警标志置 / 清
TEST(DeviceManager, AlarmFlagSetAndClear) {
    DeviceManager mgr;
    mgr.addDevice(makeDevice(1001, "cam-a", 10));

    mgr.setAlarmFlag(1001, true);
    EXPECT_EQ(mgr.device(1001).alarmFlag, 1u);

    mgr.setAlarmFlag(1001, false);
    EXPECT_EQ(mgr.device(1001).alarmFlag, 0u);
}

// TC-UT-DM-007：查不存在设备返回无效默认值
TEST(DeviceManager, MissingDeviceReturnsDefault) {
    DeviceManager mgr;
    const auto d = mgr.device(999);

    EXPECT_EQ(d.deviceId, 0u);
    EXPECT_FALSE(mgr.contains(999));
}

// TC-UT-DM-008：全量目录为拷贝，顺序一致，改动返回值不影响内部表
TEST(DeviceManager, DevicesAreCopyInOrder) {
    DeviceManager mgr;
    mgr.addDevice(makeDevice(1001, "cam-a", 10));
    mgr.addDevice(makeDevice(1002, "cam-b", 10));

    auto list = mgr.devices();
    ASSERT_EQ(list.size(), 2u);
    EXPECT_EQ(list[0].deviceId, 1001u);
    EXPECT_EQ(list[1].deviceId, 1002u);

    list[0].name = "hacked"; // 改返回向量，不应回写内部表

    const auto again = mgr.devices();
    EXPECT_EQ(again[0].name, "cam-a");
}

// TC-UT-DM-009：clear 清空设备表
TEST(DeviceManager, ClearEmptiesTable) {
    DeviceManager mgr;
    mgr.addDevice(makeDevice(1001, "cam-a", 10));
    mgr.addDevice(makeDevice(1002, "cam-b", 10));

    mgr.clear();

    EXPECT_EQ(mgr.count(), 0u);
    EXPECT_TRUE(mgr.devices().empty());
}

// TC-UT-DM-010：对不存在设备更新心跳 / 告警标志为空操作
TEST(DeviceManager, UpdateMissingIsNoOp) {
    DeviceManager mgr;
    mgr.updateHeartbeat(5, 123456789LL);
    mgr.setAlarmFlag(5, true);

    EXPECT_EQ(mgr.count(), 0u);
    EXPECT_FALSE(mgr.contains(5));
}
