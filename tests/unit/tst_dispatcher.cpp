// TC-UT-DP：StreamDispatcher 纯内存订阅表操作单元测试
//
// 不启网络、不弹界面；会话以伪造唯一指针标识（表内只做指针比较，不触碰 socket），
// Gateway 指针传空，表方法不触发实际下发。覆盖订阅登记、去重、退订、退订全部、
// 多客户端同通道、跨通道隔离与空通道查询。
#include <gtest/gtest.h>

#include <QVector>

#include "platform/dispatcher.h"
#include "platform/session.h"

using platform::Session;
using platform::StreamDispatcher;

namespace {

// 伪造唯一会话指针：表内仅按指针值比较，不调用任何 Session 方法。
Session* sid(std::uintptr_t v)
{
    return reinterpret_cast<Session*>(v);
}

} // namespace

// TC-UT-DP-001：订阅登记可查
TEST(StreamDispatcher, SubscribeAndQuery)
{
    StreamDispatcher disp(nullptr);
    Session* a = sid(0x1001);
    disp.subscribe(a, 3001, 1);

    const auto list = disp.subscribers(3001, 1);
    EXPECT_EQ(list.size(), 1);
    EXPECT_TRUE(list.contains(a));
}

// TC-UT-DP-002：同客户端同通道重复订阅去重，不叠加
TEST(StreamDispatcher, DuplicateSubscribeDedup)
{
    StreamDispatcher disp(nullptr);
    Session* a = sid(0x1001);
    disp.subscribe(a, 3001, 1);
    disp.subscribe(a, 3001, 1);

    EXPECT_EQ(disp.subscribers(3001, 1).size(), 1);
}

// TC-UT-DP-003：退订单通道，其余订阅者保留
TEST(StreamDispatcher, UnsubscribeChannel)
{
    StreamDispatcher disp(nullptr);
    Session* a = sid(0x1001);
    Session* b = sid(0x1002);
    disp.subscribe(a, 3001, 1);
    disp.subscribe(b, 3001, 1);

    disp.unsubscribe(a, 3001, 1);

    const auto list = disp.subscribers(3001, 1);
    EXPECT_EQ(list.size(), 1);
    EXPECT_TRUE(list.contains(b));
    EXPECT_FALSE(list.contains(a));
}

// TC-UT-DP-004：退订不存在订阅为空操作，不创建条目
TEST(StreamDispatcher, UnsubscribeMissingNoop)
{
    StreamDispatcher disp(nullptr);
    Session* x = sid(0x1099);
    disp.unsubscribe(x, 3001, 1);
    EXPECT_TRUE(disp.subscribers(3001, 1).isEmpty());
}

// TC-UT-DP-005：退订全部通道，清空该客户端全部订阅
TEST(StreamDispatcher, UnsubscribeAll)
{
    StreamDispatcher disp(nullptr);
    Session* a = sid(0x1001);
    disp.subscribe(a, 3001, 1);
    disp.subscribe(a, 3001, 2);
    disp.subscribe(a, 3002, 1);

    disp.unsubscribeAll(a);

    EXPECT_TRUE(disp.subscribers(3001, 1).isEmpty());
    EXPECT_TRUE(disp.subscribers(3001, 2).isEmpty());
    EXPECT_TRUE(disp.subscribers(3002, 1).isEmpty());
}

// TC-UT-DP-006：多客户端同通道
TEST(StreamDispatcher, MultiClientSameChannel)
{
    StreamDispatcher disp(nullptr);
    Session* a = sid(0x1001);
    Session* b = sid(0x1002);
    Session* c = sid(0x1003);
    disp.subscribe(a, 3001, 1);
    disp.subscribe(b, 3001, 1);
    disp.subscribe(c, 3001, 1);

    const auto list = disp.subscribers(3001, 1);
    EXPECT_EQ(list.size(), 3);
    EXPECT_TRUE(list.contains(a));
    EXPECT_TRUE(list.contains(b));
    EXPECT_TRUE(list.contains(c));
}

// TC-UT-DP-007：跨设备 / 跨通道订阅者互不混淆
TEST(StreamDispatcher, CrossChannelIsolation)
{
    StreamDispatcher disp(nullptr);
    Session* a = sid(0x1001);
    Session* b = sid(0x1002);
    disp.subscribe(a, 3001, 1);
    disp.subscribe(b, 3002, 2);

    const auto l1 = disp.subscribers(3001, 1);
    const auto l2 = disp.subscribers(3002, 2);
    EXPECT_EQ(l1.size(), 1);
    EXPECT_TRUE(l1.contains(a));
    EXPECT_FALSE(l1.contains(b));
    EXPECT_EQ(l2.size(), 1);
    EXPECT_TRUE(l2.contains(b));
    EXPECT_FALSE(l2.contains(a));
}

// TC-UT-DP-008：无订阅者通道查询返回空
TEST(StreamDispatcher, EmptyChannelSubscribersEmpty)
{
    StreamDispatcher disp(nullptr);
    EXPECT_TRUE(disp.subscribers(3001, 1).isEmpty());
}
