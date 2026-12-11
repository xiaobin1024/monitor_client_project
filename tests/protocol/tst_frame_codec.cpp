// TC-PROTO：帧成帧 / 拆包（FrameCodec）
// 覆盖：编解码往返一致、粘包、半包、篡改载荷丢弃、前导残字节定位、
//       空载荷、版本不符丢弃、载荷长度越界时保留缓冲不崩溃。
#include <cstdint>
#include <vector>
#include <gtest/gtest.h>

#include "monitor/FrameCodec.h"
#include "monitor/Codec.h"
#include "monitor/CommandCode.h"
#include "monitor/ProtocolDefs.h"

using namespace monitor;

namespace {

// 便捷构造一帧正常报文
std::vector<std::uint8_t> makeFrame(Cmd cmd, std::uint32_t devId, std::uint8_t channel,
                                    std::uint32_t seq, const std::vector<std::uint8_t>& payload) {
    return encodeFrame(static_cast<std::uint16_t>(cmd), devId, channel, seq, payload);
}

} // namespace

// 正常往返：帧头字段与载荷拆出后与入参一致
TEST(FrameCodec, RoundTrip_FieldsAndPayloadMatch) {
    const std::vector<std::uint8_t> payload{0xAA, 0xBB, 0x01, 0x02};
    const auto frame = makeFrame(Cmd::FrameReport, 1001, 3, 7, payload);

    FrameReassembler reassembler;
    reassembler.feed(frame.data(), frame.size());

    DecodedFrame out;
    ASSERT_TRUE(reassembler.pollFrame(out));
    EXPECT_EQ(out.cmd, static_cast<std::uint16_t>(Cmd::FrameReport));
    EXPECT_EQ(out.deviceId, 1001u);
    EXPECT_EQ(out.channel, 3u);
    EXPECT_EQ(out.seq, 7u);
    EXPECT_EQ(out.payload, payload);
    EXPECT_EQ(reassembler.droppedFrames(), 0u);
}

// 粘包：两帧字节拼接一次喂入，应依次取出两帧
TEST(FrameCodec, ConcatenatedFrames_BothExtracted) {
    const auto frameA = makeFrame(Cmd::DeviceRegister, 1, 0, 1, {0x01});
    const auto frameB = makeFrame(Cmd::Heartbeat, 2, 0, 2, {0x02, 0x03});

    std::vector<std::uint8_t> stream;
    stream.insert(stream.end(), frameA.begin(), frameA.end());
    stream.insert(stream.end(), frameB.begin(), frameB.end());

    FrameReassembler reassembler;
    reassembler.feed(stream.data(), stream.size());

    DecodedFrame a;
    DecodedFrame b;
    ASSERT_TRUE(reassembler.pollFrame(a));
    ASSERT_TRUE(reassembler.pollFrame(b));
    EXPECT_EQ(a.deviceId, 1u);
    EXPECT_EQ(b.deviceId, 2u);
    EXPECT_EQ(a.payload, std::vector<std::uint8_t>{0x01});
    EXPECT_EQ(b.payload, (std::vector<std::uint8_t>{0x02, 0x03}));
}

// 半包：帧拆两段喂入，第一段不足时保留缓冲，补全后取到完整帧
TEST(FrameCodec, SplitFrame_PartialThenComplete) {
    const auto frame = makeFrame(Cmd::AlertReport, 9, 1, 4, {0x09, 0x08});
    const auto split = frame.size() / 2;

    FrameReassembler reassembler;
    reassembler.feed(frame.data(), split);

    DecodedFrame out;
    EXPECT_FALSE(reassembler.pollFrame(out)); // 半包，等待下次到达

    reassembler.feed(frame.data() + split, frame.size() - split);
    ASSERT_TRUE(reassembler.pollFrame(out));
    EXPECT_EQ(out.deviceId, 9u);
    EXPECT_EQ(out.payload, (std::vector<std::uint8_t>{0x09, 0x08}));
}

// 篡改载荷：CRC 校验失败，整帧丢弃并计入异常计数
TEST(FrameCodec, TamperedPayload_DroppedAndCounted) {
    auto frame = makeFrame(Cmd::FrameReport, 5, 0, 1, {0x10, 0x20});
    frame[FRAME_HEADER_SIZE] ^= 0xFF; // 改载荷第一字节

    FrameReassembler reassembler;
    reassembler.feed(frame.data(), frame.size());

    DecodedFrame out;
    EXPECT_FALSE(reassembler.pollFrame(out));
    EXPECT_GE(reassembler.droppedFrames(), 1u);
}

// 前导残字节：魔数定位失败的垃圾前缀被丢弃，随后的正常帧仍能取出
TEST(FrameCodec, LeadingJunk_LocatedByMagic) {
    const std::vector<std::uint8_t> junk{0x00, 0xFF, 0x77, 0x13, 0xAA};
    const auto frame = makeFrame(Cmd::Heartbeat, 7, 0, 3, {0x55});

    std::vector<std::uint8_t> stream;
    stream.insert(stream.end(), junk.begin(), junk.end());
    stream.insert(stream.end(), frame.begin(), frame.end());

    FrameReassembler reassembler;
    reassembler.feed(stream.data(), stream.size());

    DecodedFrame out;
    ASSERT_TRUE(reassembler.pollFrame(out));
    EXPECT_EQ(out.deviceId, 7u);
    EXPECT_EQ(out.payload, std::vector<std::uint8_t>{0x55});
}

// 空载荷往返
TEST(FrameCodec, EmptyPayload_RoundTrip) {
    const std::vector<std::uint8_t> empty;
    const auto frame = makeFrame(Cmd::Heartbeat, 3, 0, 1, empty);

    FrameReassembler reassembler;
    reassembler.feed(frame.data(), frame.size());

    DecodedFrame out;
    ASSERT_TRUE(reassembler.pollFrame(out));
    EXPECT_TRUE(out.payload.empty());
}

// 版本不符：整帧到齐后按坏帧丢弃（版本判断先于 CRC）
TEST(FrameCodec, BadVersion_Dropped) {
    Writer hdr;
    hdr.putU32(FRAME_MAGIC);
    hdr.putU8(2); // 非当前协议版本
    hdr.putU16(static_cast<std::uint16_t>(Cmd::DeviceRegister));
    hdr.putU32(1);
    hdr.putU8(0);
    hdr.putU32(1);
    hdr.putU16(0); // payloadLen = 0
    hdr.putU16(0x0000); // CRC 任意（版本不符先于校验）

    FrameReassembler reassembler;
    const auto bad = hdr.bytes();
    reassembler.feed(bad.data(), bad.size());

    DecodedFrame out;
    EXPECT_FALSE(reassembler.pollFrame(out));
    EXPECT_GE(reassembler.droppedFrames(), 1u);
}

// 载荷长度声称越界而缓冲不足：保留缓冲等待，不崩溃、不计坏帧
TEST(FrameCodec, OversizePayloadLen_KeptWaiting) {
    Writer hdr;
    hdr.putU32(FRAME_MAGIC);
    hdr.putU8(PROTOCOL_VERSION);
    hdr.putU16(static_cast<std::uint16_t>(Cmd::FrameReport));
    hdr.putU32(1);
    hdr.putU8(0);
    hdr.putU32(1);
    hdr.putU16(0xFFFF); // 声称超长载荷，实际并未到达

    FrameReassembler reassembler;
    const auto partial = hdr.bytes();
    reassembler.feed(partial.data(), partial.size());

    DecodedFrame out;
    EXPECT_FALSE(reassembler.pollFrame(out));
    EXPECT_EQ(reassembler.droppedFrames(), 0u);
}
