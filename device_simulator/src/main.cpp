// 采集端入口：构造一路设备装配会话 DeviceSession，进入 Qt 事件循环。
// 装配细节（帧源 / 设备表 / 注册心跳 / 采集编码）都在 DeviceSession 内，
// main 只负责组装与启动；命令行参数 / 配置文件下发后续接 W6 ConfigCenter。
#include <QGuiApplication>

#include "device_simulator/device_session.h"

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);

    devsim::SessionConfig cfg;
    cfg.host = QStringLiteral("127.0.0.1");
    cfg.port = 8000;
    cfg.jpegQuality = 75;

    monitor::Device& device = cfg.device;
    device.deviceId   = 1001;
    device.name       = "采集端模拟器";
    device.location   = "本机";
    device.ip         = "127.0.0.1";
    device.channel    = 1;
    device.status     = monitor::DeviceStatus::Offline;
    device.fps        = 15;
    device.sourceType = monitor::SourceType::Virtual;
    device.lastHeartbeat = 0;
    device.alarmFlag  = 0;

    devsim::DeviceSession session(cfg);
    session.start();

    return app.exec();
}
