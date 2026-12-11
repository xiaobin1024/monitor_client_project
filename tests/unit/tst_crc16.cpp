// TC-UT：CRC-16/CCITT-FALSE 校验
// 覆盖：标准已知向量、空输入、确定性、单字节篡改可检出。
#include <cstdint>
#include <vector>
#include <gtest/gtest.h>

#include "monitor/Crc16.h"

using namespace monitor;

// CCITT-FALSE 标准已知向量：ASCII "123456789" → 0x29B1
TEST(Crc16, KnownVector_123456789) {
    const std::vector<std::uint8_t> data{'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    EXPECT_EQ(crc16Ccitt(data.data(), data.size()), 0x29B1u);
}

// 空输入：循环不执行，返回初始值 0xFFFF（不解引用空指针）
TEST(Crc16, EmptyInput_ReturnsInitValue) {
    EXPECT_EQ(crc16Ccitt(nullptr, 0), 0xFFFFu);

    const std::vector<std::uint8_t> empty;
    EXPECT_EQ(crc16Ccitt(empty.data(), empty.size()), 0xFFFFu);
}

// 同一输入两次计算结果一致（确定性，与调用次数无关）
TEST(Crc16, SameInput_IsDeterministic) {
    const std::vector<std::uint8_t> data{'h', 'e', 'l', 'l', 'o'};
    const auto a = crc16Ccitt(data.data(), data.size());
    const auto b = crc16Ccitt(data.data(), data.size());
    EXPECT_EQ(a, b);
}

// 篡改载荷任意一字节，CRC 应当变化，能被检出
TEST(Crc16, TamperedByte_ChangesCrc) {
    std::vector<std::uint8_t> data{0x10, 0x20, 0x30, 0x40};
    const auto original = crc16Ccitt(data.data(), data.size());

    data[2] ^= 0xFF;
    const auto tampered = crc16Ccitt(data.data(), data.size());
    EXPECT_NE(original, tampered);
}
