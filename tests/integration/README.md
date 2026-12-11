# 模块集成测试（TC-INT）

单进程内模块协作验证，对端用 mock / 桩 socket 隔离。随业务模块开发补充：

- 采集端：帧源 → DeviceManager → Reporter（注册、心跳、上报、配置应答）；
- 平台：Gateway → DeviceRegistry → Dispatcher / RecordStore / AlertCenter / ConfigCenter；
- 客户端：面板操作 → 请求组装（mock 平台应答）。

当前阶段（W1）尚无业务模块代码，目录先占位。
