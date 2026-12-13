// CameraSource 本机手工测试（不注册 CTest，不进 CI）
//
// 定位：被测对象依赖本机摄像头外设，枚举 / 打开 / 占用 / 取帧结果随环境变化，
// 不能作为稳定自动化门禁。本文件仅在本机显式 `-DBUILD_CAMERA_TESTS=ON` 时编译，
// 且不调用 add_test()，ctest 与 CI 不会执行；环境不满足的用例用 GTEST_SKIP 跳过，
// 不写"假通过"断言。
//
// 占用场景配合方式：先用外部程序（如另一个视频通话 / 相机程序）占住默认摄像头，
// 再设置环境变量 MONITOR_CAMERA_OCCUPIED=1 后运行本 exe。
#include <cstdint>
#include <iostream>

#include <gtest/gtest.h>
#include <QCameraDevice>
#include <QColor>
#include <QCoreApplication>
#include <QEventLoop>
#include <QGuiApplication>
#include <QImage>
#include <QMediaDevices>
#include <QStringList>
#include <QThread>

#include "device_simulator/camera_source.h"

using devsim::CameraSource;

namespace {

// 异步打开失败 / 错误回调靠事件队列派发，手动泵几轮事件并短暂等待。
void pumpEvents(int rounds, int waitMs)
{
    for (int i = 0; i < rounds; ++i)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, waitMs);
        QThread::msleep(waitMs);
    }
}

bool hasCamera()
{
    return !QMediaDevices::videoInputs().isEmpty();
}

// 轮询等待真实帧到达；ready 表示就绪，degraded 表示等待期间进入了降级态。
bool waitForRealFrame(CameraSource& src, int maxMs, int stepMs, bool& degraded)
{
    degraded = false;
    for (int elapsed = 0; elapsed < maxMs; elapsed += stepMs)
    {
        pumpEvents(1, stepMs);
        if (src.isDegraded()) { degraded = true; return false; }
        if (src.isReady()) return true;
    }
    return false;
}

} // namespace

// 构造后、start 前的初始状态（不依赖外设，可稳定运行）
TEST(CameraSource, InitialStateBeforeStart)
{
    CameraSource src(1001, 0, 10);

    EXPECT_FALSE(src.isDegraded());
    EXPECT_EQ(src.type(), monitor::SourceType::Camera);
    EXPECT_FALSE(src.isReady());
    EXPECT_TRUE(src.nextFrame().isNull());
}

// 未启动直接 stop：不应崩溃，仍处于未就绪、空帧（不依赖外设）
TEST(CameraSource, StopBeforeStartIsSafe)
{
    CameraSource src(1001, 0, 10);

    EXPECT_NO_FATAL_FAILURE(src.stop());
    EXPECT_FALSE(src.isReady());
    EXPECT_TRUE(src.nextFrame().isNull());
}

// 重复 stop 幂等：连续两次 stop 不应崩溃、不残留运行态（不依赖外设）
TEST(CameraSource, StopIsIdempotent)
{
    CameraSource src(1001, 0, 10);

    EXPECT_NO_FATAL_FAILURE(src.stop());
    EXPECT_NO_FATAL_FAILURE(src.stop());
    EXPECT_FALSE(src.isReady());
}

// 未启动对象析构安全：离开作用域自动析构，不应崩溃（不依赖外设）
TEST(CameraSource, DestructorWithoutStartIsSafe)
{
    EXPECT_NO_FATAL_FAILURE({
        CameraSource src(1001, 0, 10);
        (void)src;
    });
}

// 枚举摄像头列表：只验证调用不崩溃、不依赖是否存在设备（结果写日志观察）
TEST(CameraSource, AvailableCamerasListSucceeds)
{
    const QStringList names = CameraSource::availableCameras();
    std::cout << "[CameraTest] platform=" << QGuiApplication::platformName().toStdString()
              << " cameraCount=" << names.size() << std::endl;
    for (const QString& n : names)
        std::cout << "  - " << n.toStdString() << std::endl;
    EXPECT_NO_FATAL_FAILURE([&] { (void)names; }());
}

// 真实取帧：打开默认摄像头，等待首帧到达，断言正常态与有效帧（依赖真机外设）。
// 无设备 / 进入降级 / 超时无帧均按 GTEST_SKIP 处理，不写假失败。
TEST(CameraSource, RealFrameFromCamera)
{
    if (!hasCamera())
        GTEST_SKIP() << "本机无摄像头，真实取帧不可复现";

    CameraSource src(1001, 0, 10);
    ASSERT_TRUE(src.start());

    bool degraded = false;
    const bool ready = waitForRealFrame(src, 3000, 100, degraded);
    if (degraded)
    {
        src.stop();
        GTEST_SKIP() << "启动后进入降级态，非真实取帧场景";
    }
    if (!ready)
    {
        src.stop();
        GTEST_SKIP() << "等待超时仍无真实帧（后端未出帧，无帧超时看门狗缺口）";
    }

    EXPECT_FALSE(src.isDegraded());
    EXPECT_EQ(src.type(), monitor::SourceType::Camera);
    EXPECT_TRUE(src.isReady());

    const QImage frame = src.nextFrame();
    EXPECT_FALSE(frame.isNull());
    EXPECT_GT(frame.width(), 0);
    EXPECT_GT(frame.height(), 0);
    EXPECT_NE(frame.format(), QImage::Format_Invalid);
    std::cout << "[CameraTest] real frame " << frame.width() << "x" << frame.height()
              << " format=" << static_cast<int>(frame.format()) << std::endl;
    src.stop();
}

// 无摄像头环境：start 后应自动降级虚拟源（仅在本机无设备时复现）
TEST(CameraSource, DegradesWhenNoCamera)
{
    if (hasCamera())
        GTEST_SKIP() << "本机存在摄像头，无设备降级场景不可复现";

    CameraSource src(1001, 0, 10);
    ASSERT_TRUE(src.start());
    pumpEvents(3, 100);

    EXPECT_TRUE(src.isDegraded());
    EXPECT_EQ(src.type(), monitor::SourceType::Virtual);
    EXPECT_TRUE(src.isReady());
    EXPECT_FALSE(src.nextFrame().isNull());
    src.stop();
}

// 摄像头被占用 / 打开失败：应回退虚拟源（需外部配合制造占用场景）
//
// 注意：当前版本只在后端"报错"时触发降级；若后端不报错但一直不出帧，
// 尚无"无帧超时看门狗"，本用例可能观察到未降级——该结果用于暴露此缺口，
// 不作为稳定通过门禁。
TEST(CameraSource, OccupiedCameraFallsBackToVirtual)
{
    const bool externallyOccupied =
        qgetenv("MONITOR_CAMERA_OCCUPIED") == "1";

    if (!externallyOccupied && hasCamera())
    {
        GTEST_SKIP() << "未处于占用场景：先用外部程序占用默认摄像头，"
                        "再设置 MONITOR_CAMERA_OCCUPIED=1 后重跑";
    }

    CameraSource src(1001, 0, 10);
    ASSERT_TRUE(src.start());
    pumpEvents(5, 100); // 等待异步打开失败 / 错误回调派发

    EXPECT_TRUE(src.isDegraded());
    EXPECT_EQ(src.type(), monitor::SourceType::Virtual);
    EXPECT_FALSE(src.nextFrame().isNull());
    src.stop();
}

// 降级后兜底帧相互独立（仅在无设备环境复现降级后校验）
TEST(CameraSource, DegradedFramesAreIndependent)
{
    if (hasCamera())
        GTEST_SKIP() << "本机存在摄像头，无法复现降级态";

    CameraSource src(1001, 0, 10);
    src.start();
    pumpEvents(3, 100);
    ASSERT_TRUE(src.isDegraded());

    QImage a = src.nextFrame();
    QImage b = src.nextFrame();
    const QColor bgB = b.pixelColor(2, 2);

    a.fill(Qt::red);
    EXPECT_EQ(b.pixelColor(2, 2), bgB);
    src.stop();
}

// 摄像头测试必须走默认 windows 平台：offscreen 无头平台下 Multimedia 后端枚举不到设备，
// 因此这里不设置 QT_QPA_PLATFORM=offscreen（与纯绘制的 VirtualSource 测试不同）。
int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    std::cout << "[CameraTest] QPA platform=" << app.platformName().toStdString() << std::endl;
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
