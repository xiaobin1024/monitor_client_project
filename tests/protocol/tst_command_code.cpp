// TC-PROTO：命令码枚举值与契约第三章一致
// 覆盖：各命令码数值、采集端段 / 平台客户端段的编号区间。
#include <cstdint>
#include <gtest/gtest.h>

#include "monitor/CommandCode.h"

using namespace monitor;

// 采集端 ↔ 平台段（0x00xx）
TEST(CommandCode, DeviceSideCodes_MatchContract) {
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::DeviceRegister), 0x0001);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::RegisterAck),    0x0002);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::Heartbeat),      0x0003);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::FrameReport),     0x0010);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::SegmentReport),   0x0011);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::AlertReport),    0x0012);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::CmdAck),         0x0020);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::CmdPush),         0x0121);
}

// 平台 ↔ 客户端段（0x01xx）
TEST(CommandCode, ClientSideCodes_MatchContract) {
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::DeviceListQuery),  0x0100);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::DeviceListResp),  0x0101);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::Subscribe),        0x0102);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::Unsubscribe),     0x0103);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::FrameDispatch),    0x0104);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::PlaybackQuery),    0x0110);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::PlaybackSegment), 0x0111);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::AlertDispatch),    0x0112);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::AlertAck),         0x0113);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::ConfigApply),      0x0120);
    EXPECT_EQ(static_cast<std::uint16_t>(Cmd::ConfigAck),       0x0122);
}

// 同一方向段内编号不重复
TEST(CommandCode, Codes_AreUnique) {
    const std::uint16_t codes[] = {
        static_cast<std::uint16_t>(Cmd::DeviceRegister),
        static_cast<std::uint16_t>(Cmd::RegisterAck),
        static_cast<std::uint16_t>(Cmd::Heartbeat),
        static_cast<std::uint16_t>(Cmd::FrameReport),
        static_cast<std::uint16_t>(Cmd::SegmentReport),
        static_cast<std::uint16_t>(Cmd::AlertReport),
        static_cast<std::uint16_t>(Cmd::CmdAck),
        static_cast<std::uint16_t>(Cmd::CmdPush),
        static_cast<std::uint16_t>(Cmd::DeviceListQuery),
        static_cast<std::uint16_t>(Cmd::DeviceListResp),
        static_cast<std::uint16_t>(Cmd::Subscribe),
        static_cast<std::uint16_t>(Cmd::Unsubscribe),
        static_cast<std::uint16_t>(Cmd::FrameDispatch),
        static_cast<std::uint16_t>(Cmd::PlaybackQuery),
        static_cast<std::uint16_t>(Cmd::PlaybackSegment),
        static_cast<std::uint16_t>(Cmd::AlertDispatch),
        static_cast<std::uint16_t>(Cmd::AlertAck),
        static_cast<std::uint16_t>(Cmd::ConfigApply),
        static_cast<std::uint16_t>(Cmd::ConfigAck),
    };
    for (std::size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) {
        for (std::size_t j = i + 1; j < sizeof(codes) / sizeof(codes[0]); ++j) {
            EXPECT_NE(codes[i], codes[j]);
        }
    }
}
