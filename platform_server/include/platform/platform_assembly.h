#ifndef PLATFORM_PLATFORMASSEMBLY_H
#define PLATFORM_PLATFORMASSEMBLY_H

#include <cstdint>

#include <QObject>
#include <QString>

#include "platform/alertcenter.h"
#include "platform/configcenter.h"
#include "platform/dispatcher.h"
#include "platform/gateway.h"
#include "platform/recordstore.h"
#include "platform/registry.h"

namespace platform {

// 平台装配体（W4 单线程事件循环）：持有 Gateway 与全部下游模块，构造时统一接好
// Gateway 信号到各模块槽；start() 初始化录像存储路径并启动 Gateway 监听。
// main 只构造本类并进入事件循环，不在入口写装配逻辑；测试可直接构造本类接回环桩。
// 模块间无直接调用，全部经 Gateway 信号与下行接口解耦。
class PlatformAssembly : public QObject {
    Q_OBJECT
public:
    // dbPath：SQLite 索引库路径；frameDir：片段帧本体落盘目录。
    explicit PlatformAssembly(const QString& dbPath, const QString& frameDir,
                              QObject* parent = nullptr);
    ~PlatformAssembly() override;

    // 初始化录像存储并启动监听；监听成功返回 true。
    bool start(const QString& host, quint16 port);
    // 停止监听并关闭存储。
    void stop();

    // 暴露 Gateway 引用，便于测试接线 / 观察会话与下行。
    Gateway& gateway() { return m_gateway; }
    // 暴露下游模块引用，供装配回环测试断言各模块表内状态。
    DeviceRegistry& registry() { return m_registry; }
    StreamDispatcher& dispatcher() { return m_dispatcher; }
    RecordStore& recordStore() { return m_recordStore; }
    AlertCenter& alertCenter() { return m_alertCenter; }
    ConfigCenter& configCenter() { return m_configCenter; }

private:
    // 构造信号槽接线（Gateway 信号 → 各下游模块槽）。
    void wire();

    Gateway          m_gateway;
    DeviceRegistry   m_registry;
    StreamDispatcher m_dispatcher;
    RecordStore      m_recordStore;
    AlertCenter      m_alertCenter;
    ConfigCenter     m_configCenter;

    QString m_dbPath;
    QString m_frameDir;
    bool    m_started = false;
};

} // namespace platform

#endif // PLATFORM_PLATFORMASSEMBLY_H
