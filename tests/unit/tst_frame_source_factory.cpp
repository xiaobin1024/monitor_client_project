// TC-UT：帧源工厂 FrameSourceFactory
// 覆盖：Virtual 配置造虚拟源、未实现 File 类型回退虚拟源、Camera 配置造摄像头源实例。
// Camera 分支只在构造层校验类型，不 start、不触发外设枚举；不启网络、不弹窗。
#include <cstdint>

#include <gtest/gtest.h>
#include <QGuiApplication>
#include <QImage>

#include "device_simulator/frame_source_factory.h"

using devsim::FrameSourceFactory;
using devsim::SourceConfig;

// TC-UT-FSF-001：Virtual 配置造出虚拟源，可启动取帧
TEST(FrameSourceFactory, CreatesVirtualSource)
{
    SourceConfig cfg;
    cfg.deviceId = 2001;
    cfg.channel  = 3;
    cfg.fps      = 15;
    cfg.type     = monitor::SourceType::Virtual;

    auto src = FrameSourceFactory::createSource(cfg);
    ASSERT_NE(src, nullptr);
    EXPECT_EQ(src->type(), monitor::SourceType::Virtual);

    ASSERT_TRUE(src->start());
    const QImage frame = src->nextFrame();
    EXPECT_FALSE(frame.isNull());
}

// TC-UT-FSF-002：未实现的 File 类型回退虚拟源兜底
TEST(FrameSourceFactory, FallsBackToVirtualForFileType)
{
    SourceConfig cfg;
    cfg.deviceId = 2002;
    cfg.channel  = 1;
    cfg.fps      = 10;
    cfg.type     = monitor::SourceType::File;

    auto src = FrameSourceFactory::createSource(cfg);
    ASSERT_NE(src, nullptr);
    EXPECT_EQ(src->type(), monitor::SourceType::Virtual);
}

// TC-UT-FSF-003：Camera 配置造出摄像头源实例（构造层，不 start、不枚举外设）
TEST(FrameSourceFactory, CreatesCameraSourceInstance)
{
    SourceConfig cfg;
    cfg.deviceId = 2003;
    cfg.channel  = 2;
    cfg.fps      = 20;
    cfg.type     = monitor::SourceType::Camera;

    auto src = FrameSourceFactory::createSource(cfg);
    ASSERT_NE(src, nullptr);
    // 未 start、未进入降级，类型应为 Camera；真实取帧与降级由 manual 外设用例覆盖。
    EXPECT_EQ(src->type(), monitor::SourceType::Camera);
}

// QPainter 需 Gui 应用实例；离屏平台运行，不弹窗、不依赖显示器。
int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
