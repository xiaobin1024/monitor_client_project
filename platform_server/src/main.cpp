// 平台服务入口：构造平台装配体 PlatformAssembly，进入 Qt 事件循环。
// 装配细节（Gateway 接入、目录 / 分发 / 录像 / 告警 / 配置各模块接线）都在装配类内，
// main 只负责组装与启动；命令行参数 / 配置文件下发后续接 ConfigCenter 扩展。
#include <QCoreApplication>

#include "platform/platform_assembly.h"

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);

    const QString dataDir = QStringLiteral("data");
    platform::PlatformAssembly assembly(dataDir + QStringLiteral("/records.db"),
                                       dataDir + QStringLiteral("/frames"));

    if (!assembly.start(QStringLiteral("127.0.0.1"), 8000)) {
        return 1;
    }

    return app.exec();
}
