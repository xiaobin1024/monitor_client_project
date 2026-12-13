// TC-UT：程序化虚拟帧源 VirtualSource
// 覆盖：帧尺寸与格式、源类型、就绪状态翻转、帧序号自增、通道配色取模、
//       返回帧独立副本、运行时改色。不启网络、不依赖摄像头外设。
#include <cstdint>

#include <gtest/gtest.h>
#include <QColor>
#include <QGuiApplication>
#include <QImage>

#include "device_simulator/virtual_source.h"

using devsim::VirtualSource;

// 取某帧左上角底色（文字从 x=12 开始，(2,2) 为未被绘制覆盖的底色区域）
static QColor cornerColor(VirtualSource& src)
{
    const QImage frame = src.nextFrame();
    return frame.pixelColor(2, 2);
}

// TC-UT-VS-001 帧尺寸与像素格式
TEST(VirtualSource, FrameSizeAndFormat)
{
    VirtualSource src(1001, 0, 10);
    ASSERT_TRUE(src.start());

    const QImage frame = src.nextFrame();
    EXPECT_FALSE(frame.isNull());
    EXPECT_EQ(frame.width(), 320);
    EXPECT_EQ(frame.height(), 240);
    EXPECT_EQ(frame.format(), QImage::Format_RGB888);
}

// TC-UT-VS-002 源类型固定为虚拟源
TEST(VirtualSource, TypeIsVirtual)
{
    VirtualSource src(1001, 0, 10);
    EXPECT_EQ(src.type(), monitor::SourceType::Virtual);
}

// TC-UT-VS-003 就绪状态随 start/stop 翻转
TEST(VirtualSource, ReadyStateFlipsWithStartStop)
{
    VirtualSource src(1, 0, 10);
    EXPECT_FALSE(src.isReady());

    ASSERT_TRUE(src.start());
    EXPECT_TRUE(src.isReady());

    src.stop();
    EXPECT_FALSE(src.isReady());
}

// TC-UT-VS-004 帧序号自增
TEST(VirtualSource, FrameIndexIncrements)
{
    VirtualSource src(1, 0, 10);
    src.start();
    EXPECT_EQ(src.frameIndex(), 0u);

    src.nextFrame();
    EXPECT_EQ(src.frameIndex(), 1u);

    src.nextFrame();
    EXPECT_EQ(src.frameIndex(), 2u);
}

// TC-UT-VS-005 通道配色按色板取模（0 绿 / 1 蓝 / 2 橙 / 3 紫）
TEST(VirtualSource, ChannelColorPalette)
{
    VirtualSource ch0(1, 0, 10);
    ch0.start();
    EXPECT_EQ(cornerColor(ch0), QColor(46, 125, 50));

    VirtualSource ch1(1, 1, 10);
    ch1.start();
    EXPECT_EQ(cornerColor(ch1), QColor(21, 101, 192));

    // 通道 5 取模 5%4=1，与通道 1 同色
    VirtualSource ch5(1, 5, 10);
    ch5.start();
    EXPECT_EQ(cornerColor(ch5), QColor(21, 101, 192));
}

// TC-UT-VS-006 返回帧为独立副本，改写一帧不影响另一帧
TEST(VirtualSource, FramesAreIndependent)
{
    VirtualSource src(1, 0, 10);
    src.start();

    QImage a = src.nextFrame();
    QImage b = src.nextFrame();
    const QColor bgB = b.pixelColor(2, 2);

    a.fill(Qt::red);
    EXPECT_EQ(b.pixelColor(2, 2), bgB);
}

// TC-UT-VS-007 setChannelColor 运行时改色
TEST(VirtualSource, SetChannelColorUpdatesBackground)
{
    VirtualSource src(1, 0, 10);
    src.start();

    src.setChannelColor(2, QColor(230, 92, 0));
    const QImage frame = src.nextFrame();
    EXPECT_EQ(frame.pixelColor(2, 2), QColor(230, 92, 0));
}

// QPainter / QFont 需要 Gui 应用实例；离屏平台运行，不弹窗、不依赖显示器。
int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
