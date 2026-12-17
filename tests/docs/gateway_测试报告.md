# Gateway 集成测试报告（TC-INT-GW）

> 被测对象：`platform_server` 的 `Gateway`（`platform_server/include/platform/gateway.h`，命名空间 `platform`）
> 对应用例设计：`tests/docs/gateway_用例.md`
> 测试代码：`tests/integration/tst_gateway.cpp`
> 报告日期：2026-12-16

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Core / Network / Test） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 对端隔离 | 进程内 `Gateway` 内置 `QTcpServer`，监听 `127.0.0.1:0`（系统分配端口）；多条 `QTcpSocket` 主动连接模拟采集端 / 客户端，本地回环通信，不连真实对端、不弹界面 |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 本次新增 `test_tst_gateway` | 25 个 gtest 用例 | 25 | 0 | 100% |
| 全量 CTest 回归 | 13 个测试目标 | 13 | 0 | 100% |

单目标稳定性：`test_tst_gateway` 连跑 3 次，每次 25/25 通过，无偶发失败。

全量回归明细（CTest）：

```
 1/13  unit/tst_crc16 ................... Passed    0.06 sec
 2/13  unit/tst_codec ................... Passed    0.06 sec
 3/13  unit/tst_sequence ................ Passed    0.07 sec
 4/13  protocol/tst_frame_codec ........ Passed    0.06 sec
 5/13  protocol/tst_command_code ........ Passed    0.17 sec
 6/13  protocol/tst_payload_codec ....... Passed    0.06 sec
 7/13  unit/tst_virtual_source .......... Passed    0.14 sec
 8/13  unit/tst_device_manager .......... Passed    0.09 sec
 9/13  unit/tst_frame_source_factory ..... Passed    0.14 sec
10/13  integration/tst_reporter .......... Passed    9.03 sec
11/13  integration/tst_session ........... Passed    1.19 sec
12/13  integration/tst_gateway ............ Passed    7.29 sec
13/13  integration/tst_device_session ..... Passed    0.61 sec
100% tests passed, 0 tests failed out of 13
Total Test time (real) = 19.05 sec
```

## 三、逐条用例结果

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-GW-001 | `ListenAndConnectionEstablished` | 通过 | `listen` 返回 true；接入后首帧前会话保持 Unknown，未定型不入设备表 / 客户端列表（`sessionCount()==0`），不产生注册 / 心跳 / 订阅等业务信号 |
| TC-INT-GW-002 | `MultiDeviceRegisteredByDeviceId` | 通过 | 3 条设备连接分别注册（3001/3002/3003）；`sessionCount()==3`；`deviceSession(3001/3002/3003)` 分别命中对应会话，无错号 |
| TC-INT-GW-003 | `MultiClientRegisteredToList` | 通过 | 3 条客户端连接发目录查询；`clientSessions().size()==3`；`sessionCount()==3` |
| TC-INT-GW-004 | `MixedDeviceAndClientConcurrent` | 通过 | 2 设备 + 3 客户端同时接入；设备表 2 条、客户端列表 3 条，`sessionCount()==5`；两侧索引各自命中、互不串号 |
| TC-INT-GW-005 | `DeviceCommandCodesClassifiedAsDevice` | 通过 | 未注册直接发心跳帧（帧头 deviceId=3001）；会话定型 Device 并进入设备索引，`deviceSession(3001)` 命中 |
| TC-INT-GW-006 | `ClientCommandCodesClassifiedAsClient` | 通过 | 发订阅帧；会话定型 Client，`clientSessions().size()==1` |
| TC-INT-GW-007 | `UnknownCommandCodeStaysUnknown` | 通过 | 未识别命令码 0x0999 合法帧；角色保持 Unknown，注册 / 心跳 / 帧 / 片段 / 告警 / 订阅信号均不触发，`sessionCount()==0`，进程不崩溃 |
| TC-INT-GW-008 | `RegisterFrameDispatchedAndBound` | 通过 | 注册帧触发一次 `deviceRegistered`，带回 `Session*` 与解析出的 Device；会话 `deviceId()==3001`、fps=15；`deviceSession(3001)` 命中 |
| TC-INT-GW-009 | `HeartbeatFrameDispatched` | 通过 | 注册后心跳帧触发 `deviceHeartbeat`；带回 deviceId=3001 与心跳载荷 Device（fps=12） |
| TC-INT-GW-010 | `FrameReportDispatched` | 通过 | 帧上报触发 `deviceFrameReported`；deviceId=3001、channel=1、时间戳 1734153600123、帧序号 7、JPEG 16 字节，与写入一致 |
| TC-INT-GW-011 | `SegmentReportDispatched` | 通过 | 片段上报触发 `deviceSegmentReported`；Record recordId=7、frameCount=30，与入参一致 |
| TC-INT-GW-012 | `AlertReportDispatched` | 通过 | 告警上报触发 `alertReported`；Alert alarmId=9、deviceId=3001，与入参一致 |
| TC-INT-GW-013 | `CorruptPayloadFrameDropped` | 通过 | 帧头合法、载荷长度不足越界；帧 / 片段 / 告警信号均未触发；会话与网关状态正常，进程不崩溃 |
| TC-INT-GW-014 | `DeviceListQueryDispatched` | 通过 | 目录查询触发 `deviceListQueryReceived`，带回 `Session*` 与 seq=21 |
| TC-INT-GW-015 | `SubscribeRequestDispatched` | 通过 | 订阅触发 `subscribeRequested`；deviceId=3001、channel=1、seq=22，与写入一致 |
| TC-INT-GW-016 | `UnsubscribeRequestDispatched` | 通过 | 退订触发 `unsubscribeRequested`；deviceId=3001、seq=23，与写入一致 |
| TC-INT-GW-017 | `PlaybackQueryDispatched` | 通过 | 回放请求触发 `playbackQueryReceived`；deviceId=3001、channel=1、seq=24；起止时间戳本批占位 0 |
| TC-INT-GW-018 | `AlertAckDispatched` | 通过 | 告警确认触发 `alertAckReceived`；seq=25；alarmId 本批占位 0 |
| TC-INT-GW-019 | `ConfigApplyDispatched` | 通过 | 配置申请触发 `configApplyReceived`；deviceId=3001、Config fps=15、enabled=1，与入参一致 |
| TC-INT-GW-020 | `MultiDeviceAlternatingFramesNoCross` | 通过 | A(3001)、B(3002) 交替各发 2 次心跳；逐条核对信号来源 `Session*` 与 deviceId 严格对应，无 A 帧挂到 B 会话、无号错配 |
| TC-INT-GW-021 | `SendToDeviceDirectedDownstream` | 通过 | 在线设备 3001 下行 `sendToDevice(CmdPush, ...)` 返回 true，设备侧收到完整帧（cmd=CmdPush、deviceId=3001）；未注册设备 3099 返回 false，不产生空写 |
| TC-INT-GW-022 | `DeviceDisconnectedCleanedUp` | 通过 | 关闭设备连接后依次触发 `deviceOffline(3001, reason=2)` 与 `sessionClosed`；设备表移除该会话，复查 `deviceSession(3001)==nullptr` |
| TC-INT-GW-023 | `ClientDisconnectedCleanedUp` | 通过 | 关闭客户端连接触发 `clientDisconnected` 与 `sessionClosed`；客户端列表移除该会话，`clientSessions().size()==0` |
| TC-INT-GW-024 | `ActiveSessionsNotEvicted` | 通过 | 1 台活跃设备 + 1 个客户端等待超过一个扫描周期（5000ms+600ms），未达 15s 超时阈值；无离线信号，`sessionCount` 不变，客户端不参与超时判定 |
| TC-INT-GW-025 | `StopClosesAllSessions` | 通过 | 2 设备 + 2 客户端接入后 `stop()`；全部会话关闭，`sessionCount()==0`，客户端列表清空 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 测试桩方法名遮蔽 `QObject::connect` | 编译期类内 `connect(&gw, ...)` 被解析成脚手架类自有方法，签名不匹配 | 脚手架类 `H` 的主动连接方法命名为 `connect()`，与 `QObject::connect` 同名遮蔽 | 方法改名 `connectClient()`，类内信号连接恢复走 `QObject::connect` |
| `listen` 地址类型不匹配 | 编译期首参传 `QHostAddress::LocalHost` 枚举，与接口签名 `const QString&` 不匹配 | 测试桩直接传枚举；接口内部以 `QHostAddress(QString)` 构造 | 桩侧改传字符串 `QStringLiteral("127.0.0.1")` |
| GW-005 首次失败：非注册设备帧按帧头号查不到会话 | 只发心跳不注册，`deviceSession(3001)` 返回空；先注册再心跳的 GW-009 不受影响 | 统一登记段在载荷解析前用 `session->deviceId()` 作 key 入表，未绑定时该值为占位 `SEQ_INVALID=0`；心跳 / 帧 / 片段 / 告警分支未用帧头 deviceId 补登，导致按帧头号反查不到会话 | 设备兜底登记改为按帧头 `deviceId` 入表；注册帧分支先摘除帧头旧号，再 `bindDevice(载荷号)` 后以权威号重新入表 |
| 客户端分支重复登记兜底 | 订阅 / 退订 / 目录查询三分支各写一遍 `contains + push_back`，与开头统一登记段重复 | 早期兜底残留，存在同一条连接被重复入列的冗余路径 | 删除分支内重复兜底，仅保留开头统一登记段；客户端首次定型入列时补 `emit clientConnected(session)`，与断连信号成对 |
| 连接建立竞态（沿用 Session 批次经验） | 主动连接方 `connectToHost` 后立即 `write`，字节可能排在握手前队列，对端 `readyRead` 收不到 | 两侧连接事件异步派发，先后顺序不保证 | 桩 `connectClient()` 补 `waitForConnected(3000)`，确认真正连上后再返回写入 |

## 五、覆盖边界（本批不计入测试结论）

- **真正心跳超时踢线**：阈值固定 `HEARTBEAT_TIMEOUT_MS=15000`，自动化长等待会拖慢全量；本批仅由 GW-024 验证"活跃会话不被误踢、客户端不参与超时"。超时判定路径（`now - lastActiveTs > 阈值` → `deviceOffline(reason=1)` → 关闭会话）按代码走读核对；后续如需自动化，可把超时阈值 / 时钟做成测试可注入。
- 同设备号重连覆盖、旧会话置换：属边界重连场景，随 DeviceRegistry 批次结合目录表一并验证。
- 目录落表、订阅通道转发、告警状态流转、配置重发与 ACK 配对：归 `DeviceRegistry / StreamDispatcher / AlertCenter / ConfigCenter`，本批只把帧分发到信号。
- 客户端侧目录 / 订阅 / 回放的载荷字段序列化结构，在对应模块落地 `PayloadCodec` 后补齐。
- 独立收包线程隔离、跨线程信号槽：留 W7 线程自检阶段。
- 三进程真实闭环（采集端 ↔ platform_server ↔ monitor_client）：留 `TC-E2E`，平台进程落地后补。

## 六、结论

`Gateway` 本批约定的监听接入、多设备 / 多客户端并发登记、混合角色并发、角色定型、设备侧注册 / 心跳 / 帧 / 片段 / 告警分发、客户端侧目录查询 / 订阅 / 退订 / 回放 / 告警确认 / 配置申请分发、多连接交替上报互不串号、定向下行命中与未注册返回 false、设备 / 客户端断连清理、活跃会话不被误踢、停止关闭全部会话全部验证通过；既有 shared / 帧源 / 协议 / DeviceManager / Reporter / Session / DeviceSession 用例无回归。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
