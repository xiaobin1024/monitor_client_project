# PlatformAssembly 装配层用例设计（TC-INT-ASM）

> 被测对象：`platform_server` 的 `PlatformAssembly`（`platform_server/include/platform/platform_assembly.h`，命名空间 `platform`）
> 接口契约：`docs/类与接口设计.md` W4 平台单线程事件循环；装配体持有 Gateway 与 Registry / Dispatcher / RecordStore / AlertCenter / ConfigCenter 六模块，构造时统一接好 Gateway 信号到各模块槽
> 层级前缀：`TC-INT-ASM` 平台装配回环（进程内装配体 + 内置 Gateway，mock 对端 socket）；本批无纯逻辑单元用例，模块内部表操作已由各 `TC-UT-*` 覆盖
> 执行方式：随 `ctest` 运行；集成目标 `test_tst_platform_assembly`（`tests/integration/tst_platform_assembly.cpp`）

## 一、被测行为摘要

`PlatformAssembly` 是平台侧装配入口：`main` 只构造本类并进入事件循环，不在入口写装配逻辑。`wire()` 内完成全部 Gateway 信号 → 下游模块槽的接线；`start()` 先初始化录像存储（失败旁路降级不阻断监听）再启动 Gateway 监听，`stop()` 停监听并关闭存储。测试直接构造装配体，**不再手动 connect**，以验证装配层接线真实生效（而非测试内部自行接线）。

| 接线链路 | 上游 Gateway 信号 | 下游模块槽 | 被测要点 |
|---|---|---|---|
| 设备目录 | `deviceRegistered / deviceHeartbeat / deviceOffline / deviceListQueryReceived` | `DeviceRegistry::onRegistered / onHeartbeat / onOffline / onListQuery` | 注册入目录、目录查询应答回填 seq、离线摘除 |
| 多路分发 | `subscribeRequested / unsubscribeRequested / sessionClosed / deviceFrameReported` | `StreamDispatcher::onSubscribe / onUnsubscribe / onSessionClosed / onFrameReported` | 订阅后实时帧只推订阅客户端，载荷帧序号 / 字节一致 |
| 录像存储 | `deviceSegmentReported / playbackQueryReceived / deviceFrameReported` | `RecordStore::onSegmentReported / onPlaybackQueryReceived / onFrameReported` | 片段上报写入索引，时间段可检索 |
| 告警汇聚 | `alertReported / alertAckReceived / deviceOffline` | `AlertCenter::onAlertReported / onAlertAckReceived / onDeviceOffline` | 告警入表并广播在线客户端，离线清空 |
| 配置下发 | `configApplyReceived / commandAckReceived / deviceOffline` | `ConfigCenter::onConfigApplyReceived / onCommandAckReceived / onDeviceOffline` | 配置申请配对并向采集端下发 CmdPush，离线摘除待配对 |

> `deviceOffline` 一条信号同时连 Registry / AlertCenter / ConfigCenter 三个槽；同一次离线事件联动三模块。

## 二、用例清单

### 2.1 装配接线回环（TC-INT-ASM）

> 前置共性：进程内构造 `PlatformAssembly`，`start("127.0.0.1", 0)` 由系统分配端口；装配体内部已接线，测试不手动 connect。主动连接 socket 先 `waitForConnected(3000)` 再写帧。各模块表内状态通过装配体只读访问器（`registry() / dispatcher() / recordStore() / alertCenter() / configCenter()`）观察；下行帧在设备 / 客户端 socket 用 `FrameReassembler` 收包解帧，载荷用各 `serializeXxx / parseXxx` 往返校验。库 / 帧目录用 `QTemporaryDir` 隔离。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-ASM-001 | 注册经装配接线进入目录 | 装配体已监听 | 模拟采集端发 `DeviceRegister(0x0001)`（3001） | 目录存在 3001；回读 `deviceId / fps / name` 与注册帧一致 |
| TC-INT-ASM-002 | 目录查询经装配接线应答回填 seq | 3001、3002 已注册 | 模拟客户端发 `DeviceListQuery(0x0100)`，seq=21 | 客户端收到 `DeviceListResp(0x0101)`，seq 回填 21；列表 2 台设备 |
| TC-INT-ASM-003 | 订阅后实时帧经装配接线转发 | 设备已注册，客户端在线 | 客户端发 `Subscribe(0x0102)` 订阅 3001/1；设备发 `FrameReport(0x0010)` | 订阅客户端收到 `FrameDispatch(0x0104)`，载荷 `parseFramePayload` 还原帧序号 7、JPEG 16 字节，deviceId / channel 一致；未订阅连接不收到帧 |
| TC-INT-ASM-004 | 告警经装配接线入表并广播 | 设备已注册，客户端在线 | 设备发 `AlertReport(0x0012)`（越限 / High） | 告警表内 3001 一条；客户端收到 `AlertDispatch(0x0112)`，`parseAlert` 还原 deviceId / channel / status=Pending / message 一致 |
| TC-INT-ASM-005 | 配置申请经装配接线配对下发 | 设备已注册，客户端在线 | 客户端发 `ConfigApply(0x0120)`（3001 配置） | 配置中心待配对一条；设备会话收到 `CmdPush(0x0121)`，`parseConfig` 还原 deviceId / channel / fps / name 一致 |
| TC-INT-ASM-006 | 片段上报经装配接线写入索引 | 设备已注册 | 设备发 `SegmentReport(0x0011)`（3001/1，1000~2000，3 帧） | 索引库按设备 / 通道查询命中一条；回读 recordId / deviceId / channel / startTs / endTs / frameCount 一致 |
| TC-INT-ASM-007 | 离线一条信号联动三模块 | 设备已注册，存在一条告警、一条待配对配置 | 断开设备连接 | 目录摘除 3001；告警表清空；配置待配对清零；三模块同时响应同一次 `deviceOffline` |

## 三、覆盖边界（本批不计入测试结论）

- **实时帧旁路落盘与片段切分**：`onFrameReported` 的帧累积落盘、片段边界切分归录像闭环批次（W5）。
- **回放分段逐帧下发**：`PlaybackSegment(0x0111)` 分段下发与 PlaybackQuery 时间段载荷解析归后续联调批次。
- **模块内部表操作**：各模块配对表 / 有界淘汰 / 超时重发 / 离线摘除的纯逻辑判定，已由对应 `TC-UT-*` 单元用例覆盖，本批只验证装配接线与跨模块联动。
- **多线程并发读写**：各模块已加互斥锁，并发竞争自检随 `TC-THREAD` 阶段补；本批为单线程事件循环回环。
- **三进程真实闭环**：留 `TC-E2E`，采集端 / 客户端进程落地后补。
