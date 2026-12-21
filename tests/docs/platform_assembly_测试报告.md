# PlatformAssembly 装配层测试报告（TC-INT-ASM）

> 被测对象：`platform_server` 的 `PlatformAssembly`（`platform_server/include/platform/platform_assembly.h`，命名空间 `platform`）
> 对应用例设计：`tests/docs/platform_assembly_用例.md`
> 测试代码：`tests/integration/tst_platform_assembly.cpp`
> 报告日期：2026-12-19

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Core / Network / Sql / Test） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 对端隔离 | 集成用例进程内构造 `PlatformAssembly`（内置 `QTcpServer`，监听 `127.0.0.1:0`，系统分配端口），`QTcpSocket` 主动连接模拟采集端 / 客户端，本地回环通信，不连真实对端、不弹界面；库 / 帧目录用 `QTemporaryDir` 隔离 |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 装配回环 `test_tst_platform_assembly` | 7 个 gtest 用例 | 7 | 0 | 100% |
| 全量 CTest 回归 | 24 个测试目标 | 24 | 0 | 100% |

单目标稳定性：`test_tst_platform_assembly` 连跑多次均 7/7 通过，退出码 0，无偶发失败。

全量回归明细（CTest）：

```
 1/24  unit/tst_crc16 ......................   Passed    0.03 sec
 2/24  unit/tst_codec ......................   Passed    0.02 sec
 3/24  unit/tst_sequence ...................   Passed    0.03 sec
 4/24  protocol/tst_frame_codec ............   Passed    0.13 sec
 5/24  protocol/tst_command_code ...........   Passed    0.02 sec
 6/24  protocol/tst_payload_codec ..........   Passed    0.03 sec
 7/24  unit/tst_virtual_source .............   Passed    0.09 sec
 8/24  unit/tst_device_manager .............   Passed    0.04 sec
 9/24  unit/tst_frame_source_factory .......   Passed    0.09 sec
10/24  integration/tst_reporter ............   Passed    8.91 sec
11/24  integration/tst_session .............   Passed    1.15 sec
12/24  integration/tst_gateway ............   Passed    7.32 sec
13/24  integration/tst_device_session ......   Passed    0.55 sec
14/24  unit/tst_device_registry ............   Passed    0.05 sec
15/24  integration/tst_registry ............   Passed    0.91 sec
16/24  unit/tst_dispatcher .................   Passed    0.05 sec
17/24  integration/tst_dispatcher_loop .....   Passed    2.23 sec
18/24  unit/tst_recordstore ................   Passed    0.37 sec
19/24  integration/tst_recordstore_loop ....   Passed    0.76 sec
20/24  unit/tst_alertcenter ................   Passed    0.15 sec
21/24  integration/tst_alertcenter_loop ....   Passed    0.67 sec
22/24  unit/tst_configcenter ...............   Passed    0.08 sec
23/24  integration/tst_configcenter_loop ...   Passed    1.09 sec
24/24  integration/tst_platform_assembly ...   Passed    0.47 sec
100% tests passed, 0 tests failed out of 24
Total Test time (real) = 25.33 sec
```

## 三、逐条用例结果

### 3.1 装配接线回环（TC-INT-ASM）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-ASM-001 | `RegisteredIntoRegistry` | 通过 | 采集端 `DeviceRegister(0x0001)` 经装配接线入目录；回读 `deviceId=3001 / fps=15 / name=测试设备` 与注册帧一致 |
| TC-INT-ASM-002 | `ListQueryAnsweredThroughAssembly` | 通过 | 客户端 `DeviceListQuery(0x0100)` 经装配接线收到 `DeviceListResp(0x0101)`，seq 回填 21，列表 2 台设备 |
| TC-INT-ASM-003 | `SubscribedFrameDispatchedThroughAssembly` | 通过 | `Subscribe(0x0102)` 订阅后，`FrameReport(0x0010)` 经装配接线转发为 `FrameDispatch(0x0104)`；`parseFramePayload` 还原帧序号 7、JPEG 16 字节，deviceId / channel 一致 |
| TC-INT-ASM-004 | `AlertReportedAndBroadcastThroughAssembly` | 通过 | `AlertReport(0x0012)` 入告警表一条；客户端收到 `AlertDispatch(0x0112)`，`parseAlert` 还原 deviceId / channel / status=Pending / message=越限 一致 |
| TC-INT-ASM-005 | `ConfigApplyPushedThroughAssembly` | 通过 | `ConfigApply(0x0120)` 进配置中心待配对一条；设备会话收到 `CmdPush(0x0121)`，`parseConfig` 还原 deviceId / channel / fps / name 一致 |
| TC-INT-ASM-006 | `SegmentReportedIndexedThroughAssembly` | 通过 | `SegmentReport(0x0011)` 写入索引；按设备 / 通道查询命中一条，recordId / deviceId / channel / startTs=1000 / endTs=2000 / frameCount=3 一致 |
| TC-INT-ASM-007 | `OfflineDrivesThreeModulesThroughAssembly` | 通过 | 断开设备后同一次 `deviceOffline` 联动：目录摘除 3001、告警表清空、配置待配对清零，三模块同时响应 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 装配测试脚手架构造期监听导致偶发超时（测试代码问题，非源码问题） | 装配测试在 Release 目录 / CTest 下偶发多例 `waitUntil` 超时全挂：目录为空、无下行帧，且无解析失败 qWarning；单用例或加调度延迟（如临时 fprintf）时又能通过 | 脚手架在 `H` 成员 `assembly` 的构造体内调用 `start()` 启动监听，监听与新连接接受依赖事件循环派发，构造阶段时机偏早，存在连接 / 接受时序竞态；既有稳定集成测试均为 `H h;` 构造完成后在用例体内 `listen()` | 对齐既有稳定模板：脚手架构造只装配不启动，新增 `listen()` 方法在各用例首行 `ASSERT_TRUE(h.listen())` 启动；装配类 `start()/stop()` 口径不变。修复后单目标连跑多次 7/7，全量 24/24 无回归 |

> 说明：本批未发现平台源码接线缺陷；`wire()` 内 Gateway 信号 → 五个下游模块槽的连接、`deviceOffline` 一信号连三模块、装配体只读访问器断言均按设计生效。

## 五、覆盖边界（本批不计入测试结论）

- **实时帧旁路落盘与片段切分**：`onFrameReported` 的帧累积落盘、片段边界切分归录像闭环批次（W5）。
- **回放分段逐帧下发**：`PlaybackSegment(0x0111)` 分段下发与 PlaybackQuery 时间段载荷解析归后续联调批次。
- **模块内部表操作**：各模块配对表 / 有界淘汰 / 超时重发 / 离线摘除的纯逻辑判定，已由对应 `TC-UT-*` 单元用例覆盖，本批只验证装配接线与跨模块联动。
- **多线程并发读写**：各模块已加互斥锁，并发竞争自检随 `TC-THREAD` 阶段补；本批为单线程事件循环回环。
- **三进程真实闭环**：留 `TC-E2E`，采集端 / 客户端进程落地后补。

## 六、结论

`PlatformAssembly` 本批约定的六模块构造、Gateway 信号统一接线、目录注册与查询应答、订阅实时帧转发、告警入表广播、配置配对下发、片段索引落库、离线一信号联动目录 / 告警 / 配置三模块，全部验证通过；既有 shared / 帧源 / 协议 / DeviceManager / Reporter / Session / Gateway / DeviceSession / Registry / Dispatcher / RecordStore / AlertCenter / ConfigCenter 用例无回归，全量 24/24 目标通过。
