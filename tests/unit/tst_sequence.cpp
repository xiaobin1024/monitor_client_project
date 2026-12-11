// TC-UT：连接内自增序号生成器
// 覆盖：从 1 起、连续递增、跳过保留值 0、reset 归零重计、实例间互不影响。
#include <cstdint>
#include <gtest/gtest.h>

#include "monitor/Sequence.h"
#include "monitor/ProtocolConfig.h"

using namespace monitor;

// 首个序号从 1 起（0 保留为 SEQ_INVALID）
TEST(Sequence, StartsFromOne) {
    Sequence seq;
    EXPECT_EQ(seq.next(), 1u);
}

// 连续取号严格递增 1
TEST(Sequence, IncrementsOneByOne) {
    Sequence seq;
    EXPECT_EQ(seq.next(), 1u);
    EXPECT_EQ(seq.next(), 2u);
    EXPECT_EQ(seq.next(), 3u);
    EXPECT_EQ(seq.next(), 4u);
}

// 任何有效序号都不为保留值 0
TEST(Sequence, NeverReturnsZero) {
    Sequence seq;
    for (int i = 0; i < 100; ++i) {
        EXPECT_NE(seq.next(), SEQ_INVALID);
    }
}

// reset 后重新从 1 开始
TEST(Sequence, Reset_RestartsFromOne) {
    Sequence seq;
    seq.next();
    seq.next();
    seq.next();
    seq.reset();
    EXPECT_EQ(seq.next(), 1u);
}

// 两个独立实例序号互不影响
TEST(Sequence, IndependentInstances) {
    Sequence a;
    Sequence b;
    EXPECT_EQ(a.next(), 1u);
    EXPECT_EQ(b.next(), 1u);
    EXPECT_EQ(a.next(), 2u);
    EXPECT_EQ(b.next(), 2u);
}
