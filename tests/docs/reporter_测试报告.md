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
| 本次新增 `test_tst_reporter` | 5 个 gtest 用例 | 5 | 0 | 100% |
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
9/9  integration/tst_reporter ...... Passed (6.46 sec)
100% tests passed, 0 tests failed out of 9
```

## 三、逐条用例结果

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-RP-001 | `ConnectToLocalLoopback` | 通过 | 连上本地桩后 `platformConnected` 触发一次，桩侧已收到对端连接 |
| TC-INT-RP-002 | `RegisterSuccessRoundTrip` | 通过 | 桩收到注册帧后回 `RegisterAck(Ok)`；`registered` 信号带回 deviceId=2001、结果码 Ok(0) |
| TC-INT-RP-003 | `RegisterRejectedNoHeartbeat` | 通过 | 桩回 `RegisterAck(NoDevice(1))`；`registered` 结果码为 NoDevice；短窗口内桩侧收不到心跳帧 |
| TC-INT-RP-004 | `RegisterFrameHeaderAndPayloadMatch` | 通过 | 帧头 deviceId=2001、channel=3、seq≥1；载荷 `parseDevice` 成功，设备名 / fps / 源类型与录入一致 |
| TC-INT-RP-005 | `HeartbeatArrivesAfterRegistered` | 通过 | 注册成功后首帧心跳在 6s 窗口内到达；命令码 Heartbeat、帧头 deviceId=2001；载荷 `parseHeartbeat` 成功，fps 与录入一致 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 头文件找不到 `QSignalSpy` | 编译报 C1083 无法打开 `QSignalSpy` | `QSignalSpy` 属 Qt6 Test 模块，不在 Core / Network 内 | CMake `find_package` 补 `Test`，目标链接补 `Qt6::Test` |
| 符号 `Reporter / registered` 未声明 | 编译报 C2065 / C2653 | `Reporter` 定义在 `devsim` 命名空间，测试文件未引入 | 测试文件补 `using devsim::Reporter;` |
| 链接期 moc 符号缺失 `LNK2019` | `staticMetaObject / metaObject / qt_metacall` 无法解析 | AUTOMOC 只扫描显式列入源列表的头文件，`reporter.h` 未加入 | `add_executable` 源列表补入 `reporter.h`，重新配置后链接通过 |

## 五、覆盖边界（本批不计入测试结论）

- 断线检测与固定 2s 重连、重连后序号重置、自动重新注册：事件循环时序类场景，随下一批 `TC-INT` 补；
- `CmdPush` 下行解析、`configReceived` / `commandReceived` 信号分发与 `CmdAck` 应答：步骤 5 落地后补；
- 帧 / 片段 / 告警上行组帧与 `alertSent` 回包：步骤 4 落地后补；
- 心跳超时离线判定：属平台侧职责，不在本类覆盖。

## 六、结论

`Reporter` 本批约定的本地回环连接、注册成功 / 拒绝往返、帧头与载荷字段校验、成功后周期心跳到达全部验证通过；既有 shared / 帧源 / 协议 / DeviceManager 用例无回归。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
