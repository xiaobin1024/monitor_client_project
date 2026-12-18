# StreamDispatcher 测试报告（TC-UT-DP / TC-INT-DP）

> 被测对象：`platform_server` 的 `StreamDispatcher`（`platform_server/include/platform/dispatcher.h`，命名空间 `platform`）
> 对应用例设计：`tests/docs/dispatcher_用例.md`
> 测试代码：`tests/unit/tst_dispatcher.cpp`、`tests/integration/tst_dispatcher_loop.cpp`
> 报告日期：2026-12-17

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Core / Network / Test） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 对端隔离 | 单元用例纯内存订阅表操作（伪造唯一会话指针，不启网络）；集成用例进程内 `Gateway` 内置 `QTcpServer`，监听 `127.0.0.1:0`（系统分配端口），`QTcpSocket` 主动连接模拟采集端 / 客户端，本地回环通信，不连真实对端、不弹界面 |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 单元 `test_tst_dispatcher` | 8 个 gtest 用例 | 8 | 0 | 100% |
| 集成 `test_tst_dispatcher_loop` | 10 个 gtest 用例 | 10 | 0 | 100% |
| 全量 CTest 回归 | 17 个测试目标 | 17 | 0 | 100% |

单目标稳定性：`test_tst_dispatcher_loop` 连跑 3 次，每次 10/10 通过，无偶发失败。

全量回归明细（CTest）：

```
 1/17  unit/tst_crc16 ................... Passed    0.03 sec
 2/17  unit/tst_codec ................... Passed    0.14 sec
 3/17  unit/tst_sequence ................ Passed    0.14 sec
 4/17  protocol/tst_frame_codec ......... Passed    0.14 sec
 5/17  protocol/tst_command_code ........ Passed    0.03 sec
 6/17  protocol/tst_payload_codec ....... Passed    0.07 sec
 7/17  unit/tst_virtual_source .......... Passed    0.38 sec
 8/17  unit/tst_device_manager .......... Passed    0.11 sec
 9/17  unit/tst_frame_source_factory ..... Passed    0.22 sec
10/17  integration/tst_reporter .......... Passed    9.01 sec
11/17  integration/tst_session ........... Passed    1.22 sec
12/17  integration/tst_gateway ............ Passed    7.40 sec
13/17  integration/tst_device_session ..... Passed    0.63 sec
14/17  unit/tst_device_registry .......... Passed    0.10 sec
15/17  integration/tst_registry .......... Passed    0.96 sec
16/17  unit/tst_dispatcher ............... Passed    0.06 sec
17/17  integration/tst_dispatcher_loop ... Passed    2.27 sec
100% tests passed, 0 tests failed out of 17
Total Test time (real) = 23.06 sec
```

## 三、逐条用例结果

### 3.1 单元订阅表操作（TC-UT-DP）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-UT-DP-001 | `SubscribeAndQuery` | 通过 | 订阅 (3001,1) 后 `subscribers` 含该会话，数量 1 |
| TC-UT-DP-002 | `DuplicateSubscribeDedup` | 通过 | 同一客户端同通道重复订阅，列表仍为 1 条，不叠加 |
| TC-UT-DP-003 | `UnsubscribeChannel` | 通过 | 退订 A 后列表剩 B，A 不再在该通道订阅者中 |
| TC-UT-DP-004 | `UnsubscribeMissingNoop` | 通过 | 退订不存在订阅不崩溃、不创建条目 |
| TC-UT-DP-005 | `UnsubscribeAll` | 通过 | 客户端订三个通道后 `unsubscribeAll`，三通道订阅者均清空 |
| TC-UT-DP-006 | `MultiClientSameChannel` | 通过 | 三客户端同通道订阅，列表含三人，数量 3 |
| TC-UT-DP-007 | `CrossChannelIsolation` | 通过 | (3001,1) 与 (3002,2) 订阅者各列只含本方，不交叉混入 |
| TC-UT-DP-008 | `EmptyChannelSubscribersEmpty` | 通过 | 无订阅者通道查询返回空列表 |

### 3.2 集成信号承接与实时帧转发（TC-INT-DP）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-DP-001 | `FrameOnlyToSubscriber` | 通过 | A 订阅 (3001,1)、B 未订阅；设备上报帧后 A 收到 `FrameDispatch`，B 收不到 |
| TC-INT-DP-002 | `MultiClientBroadcastSameChannel` | 通过 | A、B 同通道订阅；设备上报帧后两人各收一条，帧序号一致 |
| TC-INT-DP-003 | `NoSubscriberFrameDropped` | 通过 | 无订阅者时设备帧不下发，客户端接收器无 `FrameDispatch` |
| TC-INT-DP-004 | `CrossChannelNoCross` | 通过 | A 订 (3001,1)，设备 3002 通道 2 上报帧；A 收不到，跨设备 / 跨通道不串流 |
| TC-INT-DP-005 | `UnsubscribeStopsDelivery` | 通过 | 退订后再上报，A 不再收到后续帧 |
| TC-INT-DP-006 | `DisconnectUnsubscribesAll` | 通过 | A 订两通道后断连，两通道订阅清空；再上报两通道帧，A 侧无下行，无悬挂写帧 |
| TC-INT-DP-007 | `DownstreamFrameCodePayloadSeq` | 通过 | 下行 `FrameDispatch(0x0104)`，载荷解析帧序号 7、JPEG 16 字节；帧头 `seq==7` 回填设备帧序号 |
| TC-INT-DP-008 | `NoSubscriberNoDownstream` | 通过 | 无订阅者设备帧丢弃，设备侧接收器无任何下行帧，进程不崩溃 |
| TC-INT-DP-009 | `DuplicateSubscribeNoDuplicateDelivery` | 通过 | 重复订阅两次后只保留一条；一帧只下发一次，不重复 |
| TC-INT-DP-010 | `MultiChannelSplitByChannel` | 通过 | A 订通道 1、B 订通道 2；A 只收通道 1 帧（帧号 7），B 只收通道 2 帧（帧号 8），各自通道与帧号对应正确 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 单元测试 `Session` 类型未声明 | 编译期 `Session* sid(...)` 报 `C2143 缺少 ; 在 * 前面`，连锁导致后续会话指针全部未声明 | 单元测试只 `using platform::StreamDispatcher`，漏了 `using platform::Session;`，裸用 `Session*` 在 `platform` 命名空间外找不到类型 | 补 `using platform::Session;` |
| 无订阅者用例断言误判接收器为空 | TC-INT-DP-008 断言 `h.recv.isEmpty()` 失败：设备连接本身也挂了接收器，接收器表非空 | 把"设备侧收不到下行帧"误写成了"接收器表为空" | 改为断言设备连接接收器 `frames.empty()`，校验无下行帧 |
| 信号→槽参数位置错位（沿用 Registry 批次经验） | 信号带头部 `Session*`，直连槽会按位置对齐导致专用化失败 | Qt 信号槽从左对齐，槽不能跳过头部参数 | 接线用 lambda 适配：`subscribeRequested / unsubscribeRequested / sessionClosed / deviceFrameReported` 经 lambda 转交 Dispatcher 槽 |
| 连接建立竞态（沿用既有经验） | 主动连接方 `connectToHost` 后立即 `write`，字节可能排在握手前队列 | 两侧连接事件异步派发，先后顺序不保证 | 桩 `connectClient()` 先 `waitForConnected(3000)`，连上后再返回写入 |

## 五、覆盖边界（本批不计入测试结论）

- **片段落盘 / 索引 / 回放下发**：归 `RecordStore`，`PlaybackSegment(0x0111)` 不在本批验证。
- **订阅合法性校验**：订阅不存在 / 离线设备本批静默忽略，不回错误码；待接 `DeviceRegistry` 后补校验与错误应答。
- **订阅 ACK / 最近帧补偿**：本批不做；新订阅者只推订阅之后新到的帧，首帧补偿留后续。
- **多线程并发读写**：订阅表已加互斥锁，并发竞争自检随 `TC-THREAD` 阶段补。
- **帧限速 / 丢帧重传 / 关键帧请求**：归后续媒体流优化批次。
- **告警流转、录像检索、配置配对**：归 `AlertCenter / RecordStore / ConfigCenter`，本批不接。
- **三进程真实闭环**：留 `TC-E2E`，平台进程与客户端落地后补。

## 六、结论

`StreamDispatcher` 本批约定的订阅登记 / 去重、退订单通道 / 全部、多客户端同通道广播、跨设备跨通道隔离、退订与断连清理、无订阅者帧丢弃、下行 `FrameDispatch` 命令码 / 载荷 / seq 回填、重复订阅不重复下发、多通道分流，全部验证通过；既有 shared / 帧源 / 协议 / DeviceManager / Reporter / Session / Gateway / DeviceSession / Registry 用例无回归。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
