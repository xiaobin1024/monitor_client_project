// TC-PROTO：结构体 ↔ 载荷字节转换（PayloadCodec）
// 覆盖：Device/Record/Alert/Config 往返、心跳/帧/ACK/注册应答往返、
//       截断载荷解析失败、帧长越限保护；不重复帧头与 CRC（见 tst_frame_codec）。
#include <cstdint>
#include <limits>
#include <string>
#include <vector>
#include <gtest/gtest.h>

#include "monitor/PayloadCodec.h"
#include "monitor/ProtocolDefs.h"

using namespace monitor;

namespace {

Device makeSampleDevice() {
    Device d;
    d.deviceId = 1001;
    d.name = "前门摄像头";
    d.location = "一楼大厅";
    d.ip = "192.168.1.21";
    d.channel = 2;
    d.status = DeviceStatus::Online;
    d.fps = 10;
    d.sourceType = SourceType::Camera;
    d.lastHeartbeat = 1734153600123ull;
    d.alarmFlag = 1;
    return d;
}

} // namespace

// TC-PROTO-PC-001：Device 全字段往返一致
TEST(PayloadCodec, DeviceRoundTrip) {
    const Device in = makeSampleDevice();
    const auto bytes = serializeDevice(in);

    Reader r(bytes.data(), bytes.size());
    Device out;
    ASSERT_TRUE(parseDevice(r, out));

    EXPECT_EQ(out.deviceId, in.deviceId);
    EXPECT_EQ(out.name, in.name);
    EXPECT_EQ(out.location, in.location);
    EXPECT_EQ(out.ip, in.ip);
    EXPECT_EQ(out.channel, in.channel);
    EXPECT_EQ(out.status, in.status);
    EXPECT_EQ(out.fps, in.fps);
    EXPECT_EQ(out.sourceType, in.sourceType);
    EXPECT_EQ(out.lastHeartbeat, in.lastHeartbeat);
    EXPECT_EQ(out.alarmFlag, in.alarmFlag);
}

// TC-PROTO-PC-002：Record 往返一致
TEST(PayloadCodec, RecordRoundTrip) {
    Record in;
    in.recordId = 501;
    in.deviceId = 1001;
    in.channel = 2;
    in.startTs = 1734150000000ull;
    in.endTs = 1734150060000ull;
    in.filePath = "records/channel2_001.mjpeg";
    in.frameCount = 120;

    const auto bytes = serializeRecord(in);
    Reader r(bytes.data(), bytes.size());
    Record out;
    ASSERT_TRUE(parseRecord(r, out));

    EXPECT_EQ(out.recordId, in.recordId);
    EXPECT_EQ(out.deviceId, in.deviceId);
    EXPECT_EQ(out.channel, in.channel);
    EXPECT_EQ(out.startTs, in.startTs);
    EXPECT_EQ(out.endTs, in.endTs);
    EXPECT_EQ(out.filePath, in.filePath);
    EXPECT_EQ(out.frameCount, in.frameCount);
}

// TC-PROTO-PC-003：Alert 往返一致，枚举按原值回读
TEST(PayloadCodec, AlertRoundTrip) {
    Alert in;
    in.alarmId = 9001;
    in.deviceId = 1001;
    in.channel = 2;
    in.type = AlertType::Detect;
    in.level = AlertLevel::High;
    in.timestamp = 1734153600456ull;
    in.status = AlertStatus::Acked;
    in.message = "画面侦测到移动目标";

    const auto bytes = serializeAlert(in);
    Reader r(bytes.data(), bytes.size());
    Alert out;
    ASSERT_TRUE(parseAlert(r, out));

    EXPECT_EQ(out.alarmId, in.alarmId);
    EXPECT_EQ(out.deviceId, in.deviceId);
    EXPECT_EQ(out.channel, in.channel);
    EXPECT_EQ(out.type, in.type);
    EXPECT_EQ(out.level, in.level);
    EXPECT_EQ(out.timestamp, in.timestamp);
    EXPECT_EQ(out.status, in.status);
    EXPECT_EQ(out.message, in.message);
}

// TC-PROTO-PC-004：Config 往返一致
TEST(PayloadCodec, ConfigRoundTrip) {
    Config in;
    in.deviceId = 1001;
    in.channel = 2;
    in.name = "前门主画面";
    in.fps = 15;
    in.threshold = 80;
    in.enabled = 1;

    const auto bytes = serializeConfig(in);
    Reader r(bytes.data(), bytes.size());
    Config out;
    ASSERT_TRUE(parseConfig(r, out));

    EXPECT_EQ(out.deviceId, in.deviceId);
    EXPECT_EQ(out.channel, in.channel);
    EXPECT_EQ(out.name, in.name);
    EXPECT_EQ(out.fps, in.fps);
    EXPECT_EQ(out.threshold, in.threshold);
    EXPECT_EQ(out.enabled, in.enabled);
}

// TC-PROTO-PC-005：心跳载荷往返一致
TEST(PayloadCodec, HeartbeatRoundTrip) {
    const Device in = makeSampleDevice();
    const auto bytes = serializeHeartbeat(in);

    Reader r(bytes.data(), bytes.size());
    Device out;
    ASSERT_TRUE(parseHeartbeat(r, out));

    EXPECT_EQ(out.status, in.status);
    EXPECT_EQ(out.fps, in.fps);
    EXPECT_EQ(out.alarmFlag, in.alarmFlag);
    EXPECT_EQ(out.lastHeartbeat, in.lastHeartbeat);
}

// TC-PROTO-PC-006：帧载荷往返一致（非空字节段）
TEST(PayloadCodec, FramePayloadRoundTrip_NonEmpty) {
    const std::vector<std::uint8_t> jpeg{0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46};
    const std::uint64_t ts = 1734153600789ull;
    const std::uint32_t frameSeq = 42;

    const auto bytes = serializeFramePayload(ts, frameSeq, jpeg.data(), jpeg.size());
    Reader r(bytes.data(), bytes.size());
    std::uint64_t outTs = 0;
    std::uint32_t outSeq = 0;
    std::vector<std::uint8_t> outJpeg;
    ASSERT_TRUE(parseFramePayload(r, outTs, outSeq, outJpeg));

    EXPECT_EQ(outTs, ts);
    EXPECT_EQ(outSeq, frameSeq);
    EXPECT_EQ(outJpeg, jpeg);
}

// TC-PROTO-PC-006：帧载荷往返一致（空字节段）
TEST(PayloadCodec, FramePayloadRoundTrip_Empty) {
    const auto bytes = serializeFramePayload(123456789ull, 7, nullptr, 0);

    Reader r(bytes.data(), bytes.size());
    std::uint64_t outTs = 0;
    std::uint32_t outSeq = 0;
    std::vector<std::uint8_t> outJpeg;
    ASSERT_TRUE(parseFramePayload(r, outTs, outSeq, outJpeg));

    EXPECT_EQ(outTs, 123456789ull);
    EXPECT_EQ(outSeq, 7u);
    EXPECT_TRUE(outJpeg.empty());
}

// TC-PROTO-PC-007：ACK 载荷往返（非空 / 空消息）
TEST(PayloadCodec, AckRoundTrip_NonEmptyAndEmpty) {
    const auto bytes = serializeAck(static_cast<std::uint8_t>(ResultCode::Ok), "applied");
    Reader r(bytes.data(), bytes.size());
    std::uint8_t code = 0;
    std::string msg;
    ASSERT_TRUE(parseAck(r, code, msg));
    EXPECT_EQ(code, static_cast<std::uint8_t>(ResultCode::Ok));
    EXPECT_EQ(msg, "applied");

    const auto emptyBytes = serializeAck(static_cast<std::uint8_t>(ResultCode::BadParam), "");
    Reader r2(emptyBytes.data(), emptyBytes.size());
    std::uint8_t code2 = 0;
    std::string msg2;
    ASSERT_TRUE(parseAck(r2, code2, msg2));
    EXPECT_EQ(code2, static_cast<std::uint8_t>(ResultCode::BadParam));
    EXPECT_TRUE(msg2.empty());
}

// TC-PROTO-PC-008：注册应答往返
TEST(PayloadCodec, RegisterAckRoundTrip) {
    const auto bytes = serializeRegisterAck(1001, static_cast<std::uint8_t>(ResultCode::Ok));
    Reader r(bytes.data(), bytes.size());
    std::uint32_t deviceId = 0;
    std::uint8_t code = 0;
    ASSERT_TRUE(parseRegisterAck(r, deviceId, code));

    EXPECT_EQ(deviceId, 1001u);
    EXPECT_EQ(code, static_cast<std::uint8_t>(ResultCode::Ok));
}

// TC-PROTO-PC-008b：告警确认载荷往返（alarmId + 确认状态）
TEST(PayloadCodec, AlertAckRoundTrip) {
    const auto bytes = serializeAlertAck(9001, static_cast<std::uint8_t>(AlertStatus::Acked));
    Reader r(bytes.data(), bytes.size());
    std::uint32_t alarmId = 0;
    std::uint8_t  status = 0;
    ASSERT_TRUE(parseAlertAck(r, alarmId, status));

    EXPECT_EQ(alarmId, 9001u);
    EXPECT_EQ(status, static_cast<std::uint8_t>(AlertStatus::Acked));
}

// TC-PROTO-PC-009：截断载荷解析失败，不抛异常、不越界
TEST(PayloadCodec, TruncatedPayload_FailsSafely) {
    const auto full = serializeDevice(makeSampleDevice());
    ASSERT_GE(full.size(), 3u);

    // 去掉末尾 2 字节，末字段不完整
    const std::vector<std::uint8_t> truncated(full.begin(), full.end() - 2);
    Reader r(truncated.data(), truncated.size());
    Device out;
    EXPECT_FALSE(parseDevice(r, out));
}

// TC-PROTO-PC-010：帧长超出 uint16 上限返回空，不截断
TEST(PayloadCodec, OversizeFramePayload_ReturnsEmpty) {
    const std::size_t oversize = static_cast<std::size_t>(std::numeric_limits<std::uint16_t>::max()) + 1;
    const auto bytes = serializeFramePayload(1ull, 1, nullptr, oversize);
    EXPECT_TRUE(bytes.empty());
}

// TC-PROTO-PC-011：多设备目录列表往返，数量与逐台字段一致
TEST(PayloadCodec, DeviceListRoundTrip_Multi) {
    std::vector<Device> in;
    in.push_back(makeSampleDevice());
    Device b = makeSampleDevice();
    b.deviceId = 1002;
    b.name = "后院摄像头";
    b.location = "后排围墙";
    b.ip = "192.168.1.22";
    b.fps = 12;
    in.push_back(b);

    const auto bytes = serializeDeviceList(in);
    Reader r(bytes.data(), bytes.size());
    std::vector<Device> out;
    ASSERT_TRUE(parseDeviceList(r, out));

    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out[0].deviceId, 1001u);
    EXPECT_EQ(out[0].name, "前门摄像头");
    EXPECT_EQ(out[0].fps, 10u);
    EXPECT_EQ(out[1].deviceId, 1002u);
    EXPECT_EQ(out[1].name, "后院摄像头");
    EXPECT_EQ(out[1].fps, 12u);
}

// TC-PROTO-PC-012：空目录列表往返，数量 0、列表为空
TEST(PayloadCodec, DeviceListRoundTrip_Empty) {
    const auto bytes = serializeDeviceList({});
    Reader r(bytes.data(), bytes.size());
    std::vector<Device> out;
    ASSERT_TRUE(parseDeviceList(r, out));
    EXPECT_TRUE(out.empty());
}

// TC-PROTO-PC-013：列表载荷截断（声明 2 台但只够 1 台）解析失败，不越界
TEST(PayloadCodec, DeviceListTruncated_FailsSafely) {
    std::vector<Device> in{makeSampleDevice(), makeSampleDevice()};
    const auto full = serializeDeviceList(in);
    ASSERT_GE(full.size(), 12u);

    // 砍掉末台末尾若干字节，末台字段不完整
    const std::vector<std::uint8_t> truncated(full.begin(), full.end() - 10);
    Reader r(truncated.data(), truncated.size());
    std::vector<Device> out;
    EXPECT_FALSE(parseDeviceList(r, out));
}

// TC-PROTO-PC-014：回放查询载荷往返，设备 / 通道 / 起止时间一致
TEST(PayloadCodec, PlaybackQueryRoundTrip) {
    const auto bytes = serializePlaybackQuery(1001, 2, 1734150000000ull, 1734150060000ull);
    Reader r(bytes.data(), bytes.size());
    std::uint32_t deviceId = 0;
    std::uint8_t  channel = 0;
    std::uint64_t startTs = 0;
    std::uint64_t endTs = 0;
    ASSERT_TRUE(parsePlaybackQuery(r, deviceId, channel, startTs, endTs));

    EXPECT_EQ(deviceId, 1001u);
    EXPECT_EQ(channel, 2u);
    EXPECT_EQ(startTs, 1734150000000ull);
    EXPECT_EQ(endTs, 1734150060000ull);
}

// TC-PROTO-PC-015：回放分片多帧往返，分片头与片内逐帧字节一致
TEST(PayloadCodec, PlaybackSegmentRoundTrip_MultiFrame) {
    PlaybackSegmentPayload in;
    in.recordId = 501;
    in.deviceId = 1001;
    in.channel  = 2;
    in.startTs  = 1734150000000ull;
    in.endTs    = 1734150060000ull;
    in.fragmentIndex = 1;
    in.fragmentCount = 3;
    in.firstFrameSeq = 42;

    const std::vector<std::uint8_t> j1{0xFF, 0xD8, 0xFF, 0xE0};
    const std::vector<std::uint8_t> j2{0x00, 0x10, 0x4A, 0x46, 0x49, 0x46};
    PlaybackSegmentFrame f1;
    f1.ts = 1734150000111ull; f1.frameSeq = 42; f1.jpeg = j1;
    PlaybackSegmentFrame f2;
    f2.ts = 1734150000222ull; f2.frameSeq = 43; f2.jpeg = j2;
    in.frames.push_back(f1);
    in.frames.push_back(f2);

    const auto bytes = serializePlaybackSegment(in);
    Reader r(bytes.data(), bytes.size());
    PlaybackSegmentPayload out;
    ASSERT_TRUE(parsePlaybackSegment(r, out));

    EXPECT_EQ(out.recordId, in.recordId);
    EXPECT_EQ(out.deviceId, in.deviceId);
    EXPECT_EQ(out.channel, in.channel);
    EXPECT_EQ(out.startTs, in.startTs);
    EXPECT_EQ(out.endTs, in.endTs);
    EXPECT_EQ(out.fragmentIndex, in.fragmentIndex);
    EXPECT_EQ(out.fragmentCount, in.fragmentCount);
    EXPECT_EQ(out.firstFrameSeq, in.firstFrameSeq);
    ASSERT_EQ(out.frames.size(), 2u);
    EXPECT_EQ(out.frames[0].ts, f1.ts);
    EXPECT_EQ(out.frames[0].frameSeq, f1.frameSeq);
    EXPECT_EQ(out.frames[0].jpeg, j1);
    EXPECT_EQ(out.frames[1].ts, f2.ts);
    EXPECT_EQ(out.frames[1].frameSeq, f2.frameSeq);
    EXPECT_EQ(out.frames[1].jpeg, j2);
}

// TC-PROTO-PC-016：空段往返（无录像），片内帧数为 0
TEST(PayloadCodec, PlaybackSegmentRoundTrip_Empty) {
    PlaybackSegmentPayload in;
    in.recordId = 0;
    in.deviceId = 1001;
    in.channel  = 2;
    in.startTs  = 1734150000000ull;
    in.endTs    = 1734150060000ull;
    in.fragmentIndex = 0;
    in.fragmentCount = 1;
    in.firstFrameSeq = 0;

    const auto bytes = serializePlaybackSegment(in);
    Reader r(bytes.data(), bytes.size());
    PlaybackSegmentPayload out;
    ASSERT_TRUE(parsePlaybackSegment(r, out));

    EXPECT_EQ(out.recordId, 0u);
    EXPECT_EQ(out.frames.size(), 0u);
}

// TC-PROTO-PC-017：分片载荷截断（末帧不完整）解析失败，不越界
TEST(PayloadCodec, PlaybackSegmentTruncated_FailsSafely) {
    PlaybackSegmentPayload in;
    in.recordId = 501;
    in.deviceId = 1001;
    in.channel  = 2;
    in.startTs  = 1734150000000ull;
    in.endTs    = 1734150060000ull;
    in.fragmentIndex = 0;
    in.fragmentCount = 1;
    in.firstFrameSeq = 1;
    PlaybackSegmentFrame f;
    f.ts = 1734150000111ull; f.frameSeq = 1; f.jpeg = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10};
    in.frames.push_back(f);

    const auto full = serializePlaybackSegment(in);
    ASSERT_GE(full.size(), 10u);
    const std::vector<std::uint8_t> truncated(full.begin(), full.end() - 5);
    Reader r(truncated.data(), truncated.size());
    PlaybackSegmentPayload out;
    EXPECT_FALSE(parsePlaybackSegment(r, out));
}
