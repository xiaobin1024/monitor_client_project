# ClientProtocol 集成测试报告（TC-INT-CPROTO）

> 被测对象：`monitor_client` 的 `ClientProtocol`（`monitor_client/include/client/clientprotocol.h`，命名空间 `client`）
> 对应用例设计：`tests/docs/clientprotocol_用例.md`
> 测试代码：`tests/integration/tst_clientprotocol.cpp`
> 报告日期：2026-12-24

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Core / Network / Test） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 对端隔离 | 进程内 `QTcpServer` 桩，监听 `127.0.0.1:0`（系统分配端口），回环 socket 通信 |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 本次新增 `test_tst_clientprotocol` | 13 个 gtest 用例 | 13 | 0 | 100% |
| 全量 CTest 回归 | 26 个测试目标 | 26 | 0 | 100% |

全量回归明细（CTest，总耗时 27.03s）：

```
 1/26  unit/tst_crc16 ..................... Passed (0.03 sec)
 2/26  unit/tst_codec ...................... Passed (0.03 sec)
 3/26  unit/tst_sequence ................... Passed (0.15 sec)
 4/26  protocol/tst_frame_codec ............ Passed (0.14 sec)
 5/26  protocol/tst_command_code .......... Passed (0.03 sec)
 6/26  protocol/tst_payload_codec .......... Passed (0.03 sec)
 7/26  unit/tst_virtual_source ............. Passed (0.10 sec)
 8/26  unit/tst_device_manager ............. Passed (0.05 sec)
 9/26  unit/tst_frame_source_factory ....... Passed (0.11 sec)
10/26  integration/tst_reporter ............ Passed (8.88 sec)
11/26  integration/tst_session .............. Passed (1.15 sec)
12/26  integration/tst_clientsession ....... Passed (0.47 sec)
13/26  integration/tst_clientprotocol ...... Passed (0.58 sec)
14/26  integration/tst_gateway ............. Passed (7.43 sec)
15/26  integration/tst_device_session ...... Passed (0.64 sec)
16/26  unit/tst_device_registry ............ Passed (0.15 sec)
17/26  integration/tst_registry ............ Passed (0.91 sec)
18/26  unit/tst_dispatcher ................. Passed (0.15 sec)
19/26  integration/tst_dispatcher_loop ..... Passed (2.24 sec)
20/26  unit/tst_recordstore ................ Passed (0.43 sec)
21/26  integration/tst_recordstore_loop .... Passed (0.42 sec)
22/26  unit/tst_alertcenter ................ Passed (0.07 sec)
23/26  integration/tst_alertcenter_loop ..... Passed (0.75 sec)
24/26  unit/tst_configcenter ............... Passed (0.20 sec)
25/26  integration/tst_configcenter_loop ..... Passed (1.27 sec)
26/26  integration/tst_platform_assembly .... Passed (0.54 sec)
100% tests passed, 0 tests failed out of 26
```

## 三、逐条用例结果

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-CPROTO-001 | `DownlinkDeviceListParsed` | 通过 | `DeviceListResp` 解出 1 台设备，deviceId / 名称 / fps 与样例一致 |
| TC-INT-CPROTO-002 | `DownlinkFrameDispatchParsed` | 通过 | `FrameDispatch` 解出 deviceId/channel/ts/frameSeq，JPEG 字节与写入一致 |
| TC-INT-CPROTO-003 | `DownlinkPlaybackSegmentParsed` | 通过 | `PlaybackSegment` 解出 recordId / 分片序号 / 片内帧序列，frameSeq 一致 |
| TC-INT-CPROTO-004 | `DownlinkAlertParsed` | 通过 | `AlertDispatch` 解出 alarmId/deviceId/状态/消息，与样例一致 |
| TC-INT-CPROTO-005 | `DownlinkConfigAckParsed` | 通过 | `ConfigAck` 解出结果码 / 消息，帧头 deviceId/channel/seq=77 一致 |
| TC-INT-CPROTO-006 | `TruncatedPayloadDropped` | 通过 | 截断目录应答载荷不触发目录 / 告警信号，不崩溃 |
| TC-INT-CPROTO-007 | `UpstreamQueryDeviceList` | 通过 | 上行 `DeviceListQuery` 空帧、seq 非 0，`pendingCount()==1` |
| TC-INT-CPROTO-008 | `UpstreamSubscribeAndUnsubscribe` | 通过 | 上行 `Subscribe/Unsubscribe` 帧头正确、载荷为空，`pendingCount()==0` |
| TC-INT-CPROTO-009 | `UpstreamQueryPlayback` | 通过 | 上行 `PlaybackQuery` 载荷回解设备 / 通道 / 起止时间一致，`pendingCount()==1` |
| TC-INT-CPROTO-010 | `UpstreamAckAlert` | 通过 | 上行 `AlertAck` 载荷回解 alarmId / 状态一致，`pendingCount()==0` |
| TC-INT-CPROTO-011 | `UpstreamApplyConfig` | 通过 | 上行 `ConfigApply` 载荷回解 fps/threshold 一致，`pendingCount()==1` |
| TC-INT-CPROTO-012 | `PendingEntryRemovedOnResponse` | 通过 | 目录应答回填 seq 后对应待配对条目出队，`pendingCount()==0` |
| TC-INT-CPROTO-013 | `DisconnectResetsPendingAndSequence` | 通过 | 桩侧关闭 peer 断开后 `pendingCount()==0`，序号器随连接复位 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 构造签名找不到重载、类型不完整 | 编译期 C2511（构造函数无重载）、C2027（使用未定义类型 `ClientSession`）、C2597（非静态成员非法引用），测试侧 `using` 声明多次声明冲突 | 头文件前置声明 `class ClientSession;` 写在全局命名空间，而被测类实际位于 `client` 命名空间内，前置声明类型与真实类型不是同一类型 | 将前置声明移入 `namespace client` 内；重新编译通过，13/13 全绿 |

## 五、覆盖边界（本批不计入测试结论）

- 目录 / 告警 / 片段 / 订阅态 / 选中态本地只读镜像：归 `ClientStore`；
- 面板展示与交互：归 UI 层；
- 装配层统一接线、`main` 入口构造：归 `ClientAssembly`；
- 配对请求超时判定、失败回退、断线自动重连：本期不实现，留后续批次；
- 独立收包线程隔离、跨线程信号槽：留 W7 线程自检阶段；
- 三进程真实闭环（采集端 ↔ platform_server ↔ monitor_client）：留 `TC-E2E`。

## 六、结论

`ClientProtocol` 本批约定的五类下行结构化解析、六类上行组帧与载荷回解、配对登记与出队、坏载荷丢弃、断线复位全部验证通过；既有 shared / 帧源 / 协议 / 采集端 / 平台 / 接入层全部用例无回归（26/26）。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
