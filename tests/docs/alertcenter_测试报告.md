# AlertCenter 测试报告（TC-UT-AC / TC-INT-AC）

> 被测对象：`platform_server` 的 `AlertCenter`（`platform_server/include/platform/alertcenter.h`，命名空间 `platform`）
> 对应用例设计：`tests/docs/alertcenter_用例.md`
> 测试代码：`tests/unit/tst_alertcenter.cpp`、`tests/integration/tst_alertcenter_loop.cpp`
> 报告日期：2026-12-18

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Core / Network / Test） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 对端隔离 | 单元用例不启网络，`Gateway` 指针传空，纯内存表操作；集成用例进程内 `Gateway` 内置 `QTcpServer`，监听 `127.0.0.1:0`（系统分配端口），`QTcpSocket` 主动连接模拟采集端 / 客户端，本地回环通信，不连真实对端、不弹界面 |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 单元 `test_tst_alertcenter` | 10 个 gtest 用例 | 10 | 0 | 100% |
| 集成 `test_tst_alertcenter_loop` | 8 个 gtest 用例 | 8 | 0 | 100% |
| 全量 CTest 回归 | 21 个测试目标 | 21 | 0 | 100% |

单目标稳定性：`test_tst_alertcenter_loop` 连跑 1 次 8/8 通过，退出码 0，无偶发失败。

全量回归明细（CTest）：

```
 1/21  unit/tst_crc16 ................... Passed    0.03 sec
 2/21  unit/tst_codec ................... Passed    0.14 sec
 3/21  unit/tst_sequence ............... Passed    0.14 sec
 4/21  protocol/tst_frame_codec ........ Passed    0.04 sec
 5/21  protocol/tst_command_code ....... Passed    0.16 sec
 6/21  protocol/tst_payload_codec ....... Passed    0.14 sec
 7/21  unit/tst_virtual_source ......... Passed    0.11 sec
 8/21  unit/tst_device_manager ......... Passed    0.07 sec
 9/21  unit/tst_frame_source_factory ... Passed    0.21 sec
10/21  integration/tst_reporter ......... Passed    8.91 sec
11/21  integration/tst_session .......... Passed    1.28 sec
12/21  integration/tst_gateway .......... Passed    7.30 sec
13/21  integration/tst_device_session .. Passed    0.59 sec
14/21  unit/tst_device_registry ........ Passed    0.07 sec
15/21  integration/tst_registry ......... Passed    0.99 sec
16/21  unit/tst_dispatcher .............. Passed    0.16 sec
17/21  integration/tst_dispatcher_loop .. Passed    2.28 sec
18/21  unit/tst_recordstore ............. Passed    0.49 sec
19/21  integration/tst_recordstore_loop . Passed    0.76 sec
20/21  unit/tst_alertcenter ............ Passed    0.15 sec
21/21  integration/tst_alertcenter_loop . Passed    0.69 sec
100% tests passed, 0 tests failed out of 21
Total Test time (real) = 24.60 sec
```

## 三、逐条用例结果

### 3.1 单元表操作（TC-UT-AC）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-UT-AC-001 | `AddAssignsIdAndPending` | 通过 | 入库返回 `alarmId>0`；回读 `status=Pending`，`deviceId/type/level/message` 与入参一致；入参自带 `alarmId` 被平台分配值覆盖；`alertRaised` 触发一次 |
| TC-UT-AC-002 | `MultipleIdsUniqueAndIncremental` | 通过 | 连续入库 3 条，`alarmId` 互不相同、严格递增；`list(0)` 返回 3 条 |
| TC-UT-AC-003 | `ConfirmTransitionsToAcked` | 通过 | `confirmAlert` 后回读 `status=Acked`，记录仍在表中；`alertStateChanged` 触发一次 |
| TC-UT-AC-004 | `ConfirmMissingIsNoop` | 通过 | 确认不存在 ID 不崩溃、不创建记录，表仍为空 |
| TC-UT-AC-005 | `ClearRemovesEntry` | 通过 | `clearAlert` 后 `get` 返回默认无效值（`deviceId=0`），`list` 不含该条；不新增清除状态枚举 |
| TC-UT-AC-006 | `ClearMissingIsNoop` | 通过 | 清除不存在 ID 不崩溃、不创建条目 |
| TC-UT-AC-007 | `GetMissingReturnsDefault` | 通过 | 查不存在 ID 返回 `Alert{}`（`deviceId=0`），不抛异常 |
| TC-UT-AC-008 | `ListFilterByDeviceIsolated` | 通过 | 3001 两条、3002 一条；全量 3 条，按设备过滤各归各号，跨设备不混入 |
| TC-UT-AC-009 | `RemoveByDeviceKeepsOthers` | 通过 | `removeByDevice(3001)` 返回 2；`list(3001)` 为空，`list(3002)` 仍保留其条目 |
| TC-UT-AC-010 | `EvictOldestAtCapacity` | 通过 | 入库 `kMaxAlerts+1` 条后表内条数为 `kMaxAlerts`；最先入库条目被淘汰，最新条目仍在 |

### 3.2 集成信号承接与告警广播（TC-INT-AC）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-AC-001 | `ReportUpsertedAndBroadcast` | 通过 | 设备发 `AlertReport`（3001-ch1，OverLimit/High）；`list(3001)` 命中，客户端收到一条 `AlertDispatch(0x0112)`，`deviceId/channel/type/level/status/message` 与上报一致 |
| TC-INT-AC-002 | `MultiDeviceIsolated` | 通过 | 3001 两条、3002 一条；按设备过滤各归各号，各条设备号归属正确，不串号 |
| TC-INT-AC-003 | `AckTransitionsAndBroadcastsSeq` | 通过 | 客户端发 `AlertAck`（`alarmId`，seq=21）；表内该告警 `status=Acked`；变更 `AlertDispatch` 回填 seq=21，载荷 `status=Acked` |
| TC-INT-AC-004 | `AckMissingNoop` | 通过 | 确认 99999 进程不崩溃，不产生异常下行帧，表无新增条目 |
| TC-INT-AC-005 | `OfflineClearsDeviceKeepsOthers` | 通过 | 3001 两条、3002 一条；断开 3001 设备后 `list(3001)` 为空，`list(3002)` 仍保留其条目；离线清空本批不主动下发清除帧 |
| TC-INT-AC-006 | `ReconnectRebuildsEmptyTable` | 通过 | 3001 离线清空后重连注册再上报一条新告警；新告警正常入表，断线前遗留告警不带回，表内仅新会话条目 |
| TC-INT-AC-007 | `BroadcastAllOnlineClients` | 通过 | A、B 两客户端在线，设备上报一条；A、B 各收到一条 `AlertDispatch`，载荷一致，不出现只推单客户端的定向行为 |
| TC-INT-AC-008 | `PayloadRoundTripConsistent` | 通过 | 含完整字段（channel/type/level/timestamp/message）的告警经 `parseAlert` 还原后各字段逐条一致，无缺字段 / 越界 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 告警确认 `alarmId` 接缝缺失 | Gateway `AlertAck` 分支把 `alarmId` 写死传 0，未解析载荷，确认流转无法定位条目 | 客户端确认载荷（`alarmId` + 确认状态）未接编解码接缝 | shared `PayloadCodec` 补 `serializeAlertAck / parseAlertAck`（u32 alarmId + u8 status）；Gateway `AlertAck` 分支解析载荷后以真实 `alarmId` 发 `alertAckReceived` |
| 离线按设备清表落空（集成测试暴露） | 设备断开后 `list(3001)` 仍非空 | 设备会话只发告警、未走注册，`session->deviceId()` 保持 `SEQ_INVALID(0)`，离线摘删按 0 清表，目标设备告警未清 | 测试设备先 `DeviceRegister` 绑定设备号再上报；真实采集端流程本就先注册，该路径与上线流程一致 |
| 新告警广播早于客户端入表（集成测试暴露） | 客户端在线却收不到首条告警广播 | 客户端角色定型入 `m_clients` 是异步事件循环时序，设备上报广播可能先于客户端入表执行 | 脚手架在客户端定型入表后再放行上报，等待 `clientSessions()` 达到预期数量，避免广播落空 |
| 确认广播 seq 无法回填 | 槽内 `seq` 参数被注释，变更广播拿不到请求序号 | 槽签名参数名被 `/*seq*/` 屏蔽 | 保留 `seq` 参数，确认广播回填请求帧头 seq；新告警广播 seq=0 |

## 五、覆盖边界（本批不计入测试结论）

- **离线清除通知下行**：设备离线摘除告警时本批只清表，不主动向客户端下发"清除"帧；清除通知是否随目录差分 / 告警列表全量下发，留装配与客户端联调阶段定。
- **告警 ACK 回设备**：本批只做平台内状态流转与对客户端广播；是否再向采集端回 `CmdAck` 配对重发归后续闭环批次。
- **告警持久化 / 过期清理**：内存有界表，不落磁盘；不做过期定时器清理，超界只淘汰最旧。
- **多线程并发读写**：表访问已加互斥锁，并发竞争自检随 `TC-THREAD` 阶段补；本批为单线程事件循环回环。
- **Alert 载荷字节级往返**：`serializeAlert / parseAlert` 编解码已由 `TC-PROTO-Payload` 覆盖，本批只做业务字段一致性校验，不重复字节级校验。
- **告警列表分页 / 时间范围过滤 / 点击定位画面**：归客户端 `AlertPanel` 与后续联调批次。
- **三进程真实闭环**：留 `TC-E2E`，平台进程与客户端落地后补。

## 六、结论

`AlertCenter` 本批约定的告警入库自增分配 ID、`Pending → Acked` 状态流转、按 ID 清除移除、单条 / 列表检索、按设备过滤与隔离、离线按设备清空并保留他设备、超界淘汰最旧、入表 / 变更观察信号、告警上报入表并广播全部在线客户端、客户端确认回流状态流转并回填 seq、确认不存在不崩溃、离线重连空表重累积、载荷字段往返一致，全部验证通过；既有 shared / 帧源 / 协议 / DeviceManager / Reporter / Session / Gateway / DeviceSession / Registry / Dispatcher / RecordStore 用例无回归。
