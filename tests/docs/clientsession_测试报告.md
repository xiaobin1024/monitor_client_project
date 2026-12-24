# ClientSession 集成测试报告（TC-INT-CSES）

> 被测对象：`monitor_client` 的 `ClientSession`（`monitor_client/include/client/clientsession.h`，命名空间 `client`）
> 对应用例设计：`tests/docs/clientsession_用例.md`
> 测试代码：`tests/integration/tst_clientsession.cpp`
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
| 本次新增 `test_tst_clientsession` | 8 个 gtest 用例 | 8 | 0 | 100% |
| 全量 CTest 回归 | 25 个测试目标 | 25 | 0 | 100% |

全量回归明细（CTest，总耗时 25.98s）：

```
 1/25  unit/tst_crc16 ..................... Passed
 2/25  unit/tst_codec ...................... Passed
 3/25  unit/tst_sequence ................... Passed
 4/25  protocol/tst_frame_codec ............ Passed
 5/25  protocol/tst_command_code .......... Passed
 6/25  protocol/tst_payload_codec .......... Passed
 7/25  unit/tst_virtual_source ............. Passed
 8/25  unit/tst_device_manager ............. Passed
 9/25  unit/tst_frame_source_factory ....... Passed
10/25  integration/tst_reporter ............ Passed (8.86 sec)
11/25  integration/tst_session ............. Passed (1.15 sec)
12/25  integration/tst_clientsession ....... Passed (0.45 sec)
13/25  integration/tst_gateway ............. Passed (7.29 sec)
14/25  integration/tst_device_session ...... Passed (0.55 sec)
15/25  unit/tst_device_registry ............ Passed (0.16 sec)
16/25  integration/tst_registry ............. Passed (0.94 sec)
17/25  unit/tst_dispatcher ................. Passed (0.06 sec)
18/25  integration/tst_dispatcher_loop ..... Passed (2.27 sec)
19/25  unit/tst_recordstore ................ Passed (0.46 sec)
20/25  integration/tst_recordstore_loop ..... Passed (0.44 sec)
21/25  unit/tst_alertcenter ................ Passed (0.07 sec)
22/25  integration/tst_alertcenter_loop .... Passed (0.79 sec)
23/25  unit/tst_configcenter ............... Passed (0.09 sec)
24/25  integration/tst_configcenter_loop ... Passed (1.09 sec)
25/25  integration/tst_platform_assembly .. Passed (0.49 sec)
100% tests passed, 0 tests failed out of 25
```

## 三、逐条用例结果

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-CSES-001 | `ConnectEstablishesConnection` | 通过 | `connectTo` 后 `connected` 触发，`isConnected()==true`，对端地址非空、`peerPort()!=0` |
| TC-INT-CSES-002 | `DownlinkFullFrameEmittedWithFields` | 通过 | 一条 `DeviceListResp`（deviceId=1001、channel=2、seq=11、3 字节载荷）到达，触发一次 `frameReceived`；帧头与载荷字节与写入一致 |
| TC-INT-CSES-003 | `CoalescedBytesSplitIntoTwoFrames` | 通过 | `DeviceListResp`(seq=21) 与 `FrameDispatch`(seq=22) 拼接一次写入，拆成两条信号，命令码、deviceId、channel、seq 次序与写入一致 |
| TC-INT-CSES-004 | `HalfFrameCompletesThenEmits` | 通过 | 先写半帧窗口内无信号；补写后半段后解出一条完整帧，命令码 / seq 与原帧一致 |
| TC-INT-CSES-005 | `SendFrameUpstreamReceivedByPeer` | 通过 | `send(DeviceListQuery, 0, 0, 41, 载荷)` 后桩侧收到一条 `DeviceListQuery`；帧头 deviceId/channel/seq 正确，载荷回解与入参一致 |
| TC-INT-CSES-006 | `DisconnectEmitsAndStateReset` | 通过 | `disconnectFrom()` 触发 `disconnected`，`isConnected()==false` |
| TC-INT-CSES-007 | `PeerClosedEmitsDisconnected` | 通过 | 桩侧关闭 peer 后客户端收到 `disconnected`，`isConnected()==false` |
| TC-INT-CSES-008 | `SendWhenNotConnectedIsNoOp` | 通过 | 未连接时 `send` 直接返回，不崩溃、不写 socket；状态与对端信息保持空 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 测试 helper 连接地址编译报错 | 编译期 C2660：`connectAndWait` 实参被匹配成 `(ClientSession, quint16, milliseconds)`，QString 参未被识别 | 误用 `QHostAddress::LocalHost.toString()`：`LocalHost` 是枚举值，不能调用实例方法 `toString()`，类型解析失败 | helper 调用处改为字面量 `QStringLiteral("127.0.0.1")`；编译通过后 8/8 全绿 |

## 五、覆盖边界（本批不计入测试结论）

- 按命令码解析下行载荷、上行组载荷、序号分配、请求—应答配对：归后续 `ClientProtocol` 批次；
- 目录 / 告警 / 片段 / 选中态本地镜像：归 `ClientStore`；
- 断线自动重连、心跳保活：本期不实现，留后续批次；
- 独立收包线程隔离、跨线程信号槽：留 W7 线程自检阶段；
- 三进程真实闭环（采集端 ↔ platform_server ↔ monitor_client）：留 `TC-E2E`。

## 六、结论

`ClientSession` 本批约定的主动连接建立、下行完整帧上交字段校验、粘包拆分、半包续包、上行组帧回环校验、主动与异常断线复位、未连接发包空操作全部验证通过；既有 shared / 帧源 / 协议 / 采集端 / 平台全部用例无回归（25/25）。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
