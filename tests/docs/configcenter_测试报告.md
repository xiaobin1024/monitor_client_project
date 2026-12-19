# ConfigCenter 测试报告（TC-UT-CC / TC-INT-CC）

> 被测对象：`platform_server` 的 `ConfigCenter`（`platform_server/include/platform/configcenter.h`，命名空间 `platform`）
> 对应用例设计：`tests/docs/configcenter_用例.md`
> 测试代码：`tests/unit/tst_configcenter.cpp`、`tests/integration/tst_configcenter_loop.cpp`
> 报告日期：2026-12-19

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Core / Network / Test） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 对端隔离 | 单元用例不启网络，`Gateway` 指针传空，纯内存配对表操作；集成用例进程内 `Gateway` 内置 `QTcpServer`，监听 `127.0.0.1:0`（系统分配端口），`QTcpSocket` 主动连接模拟采集端 / 客户端，本地回环通信，不连真实对端、不弹界面 |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 单元 `test_tst_configcenter` | 10 个 gtest 用例 | 10 | 0 | 100% |
| 集成 `test_tst_configcenter_loop` | 8 个 gtest 用例 | 8 | 0 | 100% |
| 全量 CTest 回归 | 23 个测试目标 | 23 | 0 | 100% |

单目标稳定性：`test_tst_configcenter` 连跑 1 次 10/10 通过，`test_tst_configcenter_loop` 连跑 1 次 8/8 通过，退出码 0，无偶发失败。

全量回归明细（CTest）：

```
 1/23  unit/tst_crc16 ................... Passed    0.03 sec
 2/23  unit/tst_codec ................... Passed    0.14 sec
 3/23  unit/tst_sequence ............... Passed    0.14 sec
 4/23  protocol/tst_frame_codec ........ Passed    0.04 sec
 5/23  protocol/tst_command_code ....... Passed    0.16 sec
 6/23  protocol/tst_payload_codec ...... Passed    0.14 sec
 7/23  unit/tst_virtual_source ......... Passed    0.11 sec
 8/23  unit/tst_device_manager ......... Passed    0.07 sec
 9/23  unit/tst_frame_source_factory ... Passed    0.21 sec
10/23  integration/tst_reporter ....... Passed    8.91 sec
11/23  integration/tst_session .......... Passed    1.28 sec
12/23  integration/tst_gateway ........... Passed    7.50 sec
13/23  integration/tst_device_session .. Passed    0.67 sec
14/23  unit/tst_device_registry ........ Passed    0.06 sec
15/23  integration/tst_registry ......... Passed    0.94 sec
16/23  unit/tst_dispatcher .............. Passed    0.05 sec
17/23  integration/tst_dispatcher_loop .. Passed    2.27 sec
18/23  unit/tst_recordstore ............. Passed    0.35 sec
19/23  integration/tst_recordstore_loop . Passed    0.75 sec
20/23  unit/tst_alertcenter ............ Passed    0.15 sec
21/23  integration/tst_alertcenter_loop . Passed    0.66 sec
22/23  unit/tst_configcenter ............ Passed    0.08 sec
23/23  integration/tst_configcenter_loop . Passed    1.24 sec
100% tests passed, 0 tests failed out of 23
Total Test time (real) = 25.68 sec
```

## 三、逐条用例结果

### 3.1 单元配对表与重发判定（TC-UT-CC）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-UT-CC-001 | `ApplyRegistersEntry` | 通过 | 申请返回 `seq>0`，`pendingCount(0/3001)=1`；回读表内配置 `deviceId/channel/fps/threshold/enabled` 与入参一致 |
| TC-UT-CC-002 | `SeqUniqueAndIncremental` | 通过 | 连续申请 3 条，平台分配 `seq` 互不相同；全量待配对 3 条 |
| TC-UT-CC-003 | `AckOkDequeuesAndReportsSuccess` | 通过 | `onAck(seq, Ok)` 后条目出队，触发 `configApplied(3001, true)`，表内清空 |
| TC-UT-CC-004 | `AckFailDequeuesAndReportsFailure` | 通过 | `onAck(seq, NoDevice)` 后条目出队，触发 `configApplied(3001, false)` |
| TC-UT-CC-005 | `AckMissingIsNoop` | 通过 | ACK 不存在 seq 不崩溃、不创建条目，表仍为空 |
| TC-UT-CC-006 | `OfflineRemovesDeviceKeepsOthers` | 通过 | 3001 两条、3002 一条；离线摘除 3001 后 `pendingCount(3001)=0`，3002 条目保留 |
| TC-UT-CC-007 | `NotDueNoRetry` | 通过 | 未到超时点 `tickRetry()` 不重发，条目仍在配对表 |
| TC-UT-CC-008 | `DueRetriesKeepsEntry` | 通过 | 到点且未超上限重发一次，条目仍在表内，配置回读一致 |
| TC-UT-CC-009 | `ExpiredTimesOutAndFails` | 通过 | 重发达上限出队，触发 `configTimeout` 一次 + `configApplied(3001, false)`，表内清空 |
| TC-UT-CC-010 | `RetryConfigSettable` | 通过 | 重发间隔 / 上限可配置；非法负值被忽略不崩溃；缺省构造后可正常登记 |

### 3.2 集成信号承接与配置下发回环（TC-INT-CC）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-CC-001 | `ApplyPushedAndAckOk` | 通过 | 客户端 `ConfigApply(0x0120)` 申请；设备收到一条 `CmdPush(0x0121)`，回 `CmdAck(0x0020, Ok)` 后配对出队，`configApplied(3001, true)` |
| TC-INT-CC-002 | `AckFailReportsFailure` | 通过 | 设备回 `NoDevice` 失败码，配对出队并上报 `configApplied(3001, false)` |
| TC-INT-CC-003 | `OfflineDeviceNotQueued` | 通过 | 无 3009 设备会话时申请，不下发 `CmdPush`、不进重发队列，`pendingCount(3009)=0`，上报失败 |
| TC-INT-CC-004 | `RetryThenExpire` | 通过 | 设备在线不回 ACK；首条下发后重发一次，达上限触发 `configTimeout` 与 `configApplied(3001, false)`，条目清空 |
| TC-INT-CC-005 | `MultiDeviceIsolated` | 通过 | 3001、3002 分别申请；只回 3001 的 ACK，3001 记成功、3002 仍待配对，ACK 不串号 |
| TC-INT-CC-006 | `OfflineRemovesPending` | 通过 | 3001 有待配对条目，断开设备后条目移除，后续扫描不再向其重发 |
| TC-INT-CC-007 | `PayloadRoundTripConsistent` | 通过 | `CmdPush` 载荷经 `parseConfig` 还原，`deviceId/channel/name/fps/threshold/enabled` 逐条一致，无缺字段 / 越界 |
| TC-INT-CC-008 | `DuplicateAckIsNoop` | 通过 | 条目首次 ACK 出队后，再回同一 seq 的 ACK 为空操作，不重复触发结果信号 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 指令 ACK 分支未转信号（源码接缝补齐） | 平台收到采集端 `CmdAck` 后无配对回流，ConfigCenter 无法出队 | 预留分支只 `return` 丢弃，未接 `parseAck` 解析，也未定义对应信号 | Gateway 补 `commandAckReceived(Session*, seq, resultCode)` 信号；`CmdAck` 分支 `parseAck` 解析载荷后 emit 真实 `seq` + `resultCode`；ConfigCenter 槽 `onCommandAckReceived` 对接出队 |
| 既有 AlertAck 回环用例发空载荷（上批次用例同步缺口） | `tst_gateway` 的 `AlertAckDispatched` 等待 `acks` 超时失败 | AlertCenter 批次把 Gateway `AlertAck` 改为解析载荷，旧用例仍发空 `{}`，`parseAlertAck` 解析失败被丢弃；属上批次改动后用例未同步 | 用例改发 `serializeAlertAck(7, Acked)` 合法载荷，断言真实 `alarmId=7`、`seq=25`；与真实协议一致，不放宽解析失败即丢弃的口径 |

## 五、覆盖边界（本批不计入测试结论）

- **配置项合法性校验**：阈值 / 帧率 / 通道范围校验、配置版本号与增量更新归后续联调批次。
- **配置持久化**：配对表内存态，不落磁盘；平台重启后待配对条目清空。
- **多线程并发读写**：配对表已加互斥锁，并发竞争自检随 `TC-THREAD` 阶段补；本批为单线程事件循环回环。
- **Config / ACK 载荷字节级往返**：`serializeConfig / parseConfig`、`serializeAck / parseAck` 已由 `TC-PROTO-Payload` 覆盖，本批只做业务字段一致性校验，不重复字节级校验。
- **cmdType 指令类型枚举**：Reporter 侧暂占位 0，指令类型细化归后续批次。
- **三进程真实闭环**：留 `TC-E2E`，平台进程与客户端落地后补。

## 六、结论

`ConfigCenter` 本批约定的申请登记与平台序号分配、`CmdPush` 定向下发、ACK 成功 / 失败配对出队、不存在 seq 空操作、设备不在线不进重发队列、单定时器周期扫描超时重发、达上限判定失败并发 `configTimeout`、按设备离线摘除待配对、多设备配对隔离、重复 ACK 空操作、载荷字段往返一致，全部验证通过；既有 shared / 帧源 / 协议 / DeviceManager / Reporter / Session / Gateway / DeviceSession / Registry / Dispatcher / RecordStore / AlertCenter 用例无回归，全量 23/23 目标通过。
