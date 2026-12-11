// TC-UT：Codec 大端写入 / 读取游标
// 覆盖：各整数类型往返、大端字节序、字符串（ASCII / 中文 UTF-8）往返、
//       字节段往返、越界读取返回 false 且不抛异常。
#include <cstdint>
#include <string>
#include <vector>
#include <gtest/gtest.h>

#include "monitor/Codec.h"

using namespace monitor;

// 各宽度整数大端往返一致
TEST(Codec, IntegerRoundTrip) {
    Writer w;
    w.putU8(0xAB);
    w.putU16(0x1234);
    w.putU32(0xDEADBEEF);
    w.putU64(0x0123456789ABCDEFull);

    Reader r(w.bytes().data(), w.bytes().size());
    std::uint8_t  u8 = 0;
    std::uint16_t u16 = 0;
    std::uint32_t u32 = 0;
    std::uint64_t u64 = 0;

    EXPECT_TRUE(r.readU8(u8));
    EXPECT_TRUE(r.readU16(u16));
    EXPECT_TRUE(r.readU32(u32));
    EXPECT_TRUE(r.readU64(u64));

    EXPECT_EQ(u8, 0xAB);
    EXPECT_EQ(u16, 0x1234);
    EXPECT_EQ(u32, 0xDEADBEEF);
    EXPECT_EQ(u64, 0x0123456789ABCDEFull);
    EXPECT_EQ(r.remaining(), 0u);
}

// 大端（网络字节序）：高字节在前
TEST(Codec, IsBigEndian) {
    Writer w;
    w.putU16(0x1234);
    const auto& bytes = w.bytes();
    ASSERT_EQ(bytes.size(), 2u);
    EXPECT_EQ(bytes[0], 0x12);
    EXPECT_EQ(bytes[1], 0x34);
}

// 字符串往返：ASCII 与中文 UTF-8，长度前缀 + UTF-8 字节
TEST(Codec, StringRoundTrip) {
    Writer w;
    w.putString("device-01");
    w.putString("摄像头一"); // 中文 UTF-8

    Reader r(w.bytes().data(), w.bytes().size());
    std::string ascii;
    std::string chinese;
    EXPECT_TRUE(r.readString(ascii));
    EXPECT_TRUE(r.readString(chinese));

    EXPECT_EQ(ascii, "device-01");
    EXPECT_EQ(chinese, "摄像头一");
}

// 字节段往返
TEST(Codec, BytesRoundTrip) {
    const std::vector<std::uint8_t> payload{0x01, 0x02, 0x03, 0x04, 0x05};

    Writer w;
    w.putBytes(payload.data(), payload.size());

    Reader r(w.bytes().data(), w.bytes().size());
    std::vector<std::uint8_t> out;
    EXPECT_TRUE(r.readBytes(out, payload.size()));
    EXPECT_EQ(out, payload);
}

// 越界读取：返回 false，不抛异常，游标不越界
TEST(Codec, ReadOutOfBounds_ReturnsFalse) {
    const std::vector<std::uint8_t> one{0x12};
    Reader r(one.data(), one.size());

    std::uint16_t u16 = 0;
    EXPECT_FALSE(r.readU16(u16)); // 只剩 1 字节，不足 2 字节

    std::uint32_t u32 = 0;
    EXPECT_FALSE(r.readU32(u32));

    std::string s;
    EXPECT_FALSE(r.readString(s)); // 连长度前缀都读不出
}

// 空 Reader 读取全部失败
TEST(Codec, EmptyReader_ReadsFail) {
    Reader r(nullptr, 0);
    std::uint8_t v = 0;
    EXPECT_FALSE(r.readU8(v));
    EXPECT_EQ(r.remaining(), 0u);
}
