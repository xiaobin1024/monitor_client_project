# Reporter 集成测试报告（TC-INT）

> 被测对象：`device_simulator` 的 `Reporter`（`device_simulator/include/device_simulator/reporter.h`）
> 对应用例设计：`tests/docs/reporter_用例.md`
> 测试代码：`tests/integration/tst_reporter.cpp`
> 报告日期：2026-12-14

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
| 本次新增 `test_tst_reporter` | 14 个 gtest 用例 | 14 | 0 | 100% |
| 全量 CTest 回归 | 9 个测试目标 | 9 | 0 | 100% |

全量回归明细（CTest）：

```
1/9  unit/tst_crc16 ............... Passed
2/9  unit/tst_codec ............... Passed
3/9  unit/tst_sequence ............ Passed
4/9  protocol/tst_frame_codec ..... Passed
5/9  protocol/tst_command_code ..... Passed
6/9  protocol/tst_payload_codec ... Passed
7/9  unit/tst_virtual_source ....... Passed
8/9  unit/tst_device_manager ....... Passed
9/9  integration/tst_reporter ...... Passed (8.90 sec)
100% tests passed, 0 tests failed out of 9
```

## 三、逐条用例结果

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-RP-001 | `ConnectToLocalLoopback` | 通过 | `platformConnected` 触发后，再等桩侧 accept 完成，桩侧 `peer_` 就绪 |
| TC-INT-RP-002 | `RegisterSuccessRoundTrip` | 通过 | 桩收到注册帧后回 `RegisterAck(Ok)`；`registered` 信号带回 deviceId=2001、结果码 Ok(0) |
| TC-INT-RP-003 | `RegisterRejectedNoHeartbeat` | 通过 | 桩回 `RegisterAck(NoDevice(1))`；`registered` 结果码为 NoDevice；短窗口内桩侧收不到心跳帧 |
| TC-INT-RP-004 | `RegisterFrameHeaderAndPayloadMatch` | 通过 | 帧头 deviceId=2001、channel=3、seq≥1；载荷 `parseDevice` 成功，设备名 / fps / 源类型与录入一致 |
| TC-INT-RP-005 | `HeartbeatArrivesAfterRegistered` | 通过 | 注册成功后首帧心跳在 6s 窗口内到达；命令码 Heartbeat、帧头 deviceId=2001；载荷 `parseHeartbeat` 成功，fps 与录入一致 |
| TC-INT-RP-006 | `ReconnectAfterDropClearsStaleHalfFrame` | 通过 | 注入半包后断线，重连自动重注册帧命令码 / deviceId 正确，注册应答 Ok；旧残字节未污染新连接解析 |
| TC-INT-RP-007 | `FrameReportUpstream` | 通过 | 命令码 FrameReport；帧头 deviceId/channel 正确；载荷回解时间戳、帧序号、64 字节帧数据与入参一致 |
| TC-INT-RP-008 | `SegmentReportUpstream` | 通过 | 命令码 SegmentReport；载荷 recordId/起止时间/文件路径/30 帧数与入参一致 |
| TC-INT-RP-009 | `AlertReportUpstream` | 通过 | 命令码 AlertReport；载荷 alarmId/类型/级别/时间戳/状态/描述与入参一致 |
| TC-INT-RP-010 | `UpstreamBlockedBeforeRegistered` | 通过 | 未注册态帧 / 片段不发出；告警入待补发队列；桩侧窗口内无任何上行帧 |
| TC-INT-RP-011 | `CmdPushDispatchesConfigAndAcks` | 通过 | 下发 CmdPush(seq=7, Config) 触发 configReceived 与 commandReceived(7, 0, cfg)；桩侧收到 CmdAck，seq 回填 7、结果码 Ok |
| TC-INT-RP-012 | `CmdPushBadPayloadReturnsBadParam` | 通过 | 非法 Config 载荷不下发信号；桩侧收到 CmdAck，seq=9、结果码 BadParam(3) |
| TC-INT-RP-013 | `AlertAckMatchesAndEmitsSent` | 通过 | 告警上报后桩回 CmdAck(原 seq, Ok)，按 seq 配对出队，发 alertSent(alarmId=9, true) |
| TC-INT-RP-014 | `AlertBufferedOfflineThenFlushedAfterRegister` | 通过 | 未注册期间告警入队、桩侧无帧；注册成功后补发缓存告警，桩侧收到 AlertReport，deviceId=2001 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 头文件找不到 `QSignalSpy` | 编译报 C1083 无法打开 `QSignalSpy` | `QSignalSpy` 属 Qt6 Test 模块，不在 Core / Network 内 | CMake `find_package` 补 `Test`，目标链接补 `Qt6::Test` |
| 符号 `Reporter / registered` 未声明 | 编译报 C2065 / C2653 | `Reporter` 定义在 `devsim` 命名空间，测试文件未引入 | 测试文件补 `using devsim::Reporter;` |
| 链接期 moc 符号缺失 `LNK2019` | `staticMetaObject / metaObject / qt_metacall` 无法解析 | AUTOMOC 只扫描显式列入源列表的头文件，`reporter.h` 未加入 | `add_executable` 源列表补入 `reporter.h`，重新配置后链接通过 |
| RP-001 单独跑偶发 `hasPeer()==false`，全量跑偶发通过 | `ConnectToLocalLoopback` 断言桩侧 `peer_` 为空；仅单独 `-R integration` 复现 | Reporter 侧 `connected` 与桩侧 `newConnection` 是两侧各自派发的异步事件，先后顺序不保证；用例只等了 `platformConnected`，信号一到立即断言桩侧，桩槽尚未派发 | 桩补 `peerArrived` 信号与 `waitForPeer`；RP-001 先等 `platformConnected` 再等桩侧 peer 就绪后断言。非用例间依赖：各用例独立桩与端口，失败用例为进程首个用例 |
| 断线后拆包器半包缓冲未复位 | 上一条连接残留的半包 / 残字节仍在 `m_reassembler` 缓冲，重连后可能与新帧头拼接，导致首帧被误判坏帧或错位 | `onDisconnected` 只停心跳、置未注册，未清拆包器缓冲；`QTcpSocket` 重连自清自身缓冲，但 Reporter 持有的拆包器缓冲独立、不会被清 | `onDisconnected` 补 `m_reassembler.reset()`，并复位 `m_pendingRegisterSeq`、`m_deviceId`；RP-006 锁"断线半包不污染重连解析"行为 |

## 五、覆盖边界（本批不计入测试结论）

- 断线后拆包缓冲 / 配对 seq / 旧设备号复位已由 RP-006 覆盖；固定 2s 自动重连定时器的触发时序、断网恢复后的自动重注册全过程，随下一批 `TC-INT` 补；
- `CmdPush` 解析分发、`CmdAck` 应答、告警 ACK 配对出队与断连缓存补发已由 RP-011～014 覆盖；告警 ACK 超时重传（未确认告警定时重试）归 W6 `ConfigCenter`，本批不做；
- `commandReceived` 的 `cmdType` 目前占位 0，指令类型枚举待 W6 `ConfigCenter` 定义后细化；
- 心跳超时离线判定：属平台侧职责，不在本类覆盖。

## 六、结论

`Reporter` 本批约定的本地回环连接、注册成功 / 拒绝往返、帧头与载荷字段校验、成功后周期心跳到达、断线复位后重连解析、帧 / 片段 / 告警上行组帧与未注册门禁、CmdPush 下行解析分发与 CmdAck 应答、告警 ACK 配对出队与断连缓存补发全部验证通过；既有 shared / 帧源 / 协议 / DeviceManager 用例无回归。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
