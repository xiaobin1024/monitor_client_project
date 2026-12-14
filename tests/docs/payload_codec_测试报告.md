# PayloadCodec 协议测试报告（TC-PROTO）

> 被测对象：`shared` 结构体 ↔ 载荷字节转换（`shared/include/monitor/PayloadCodec.h`）
> 对应用例设计：`tests/docs/payload_codec_用例.md`
> 测试代码：`tests/protocol/tst_payload_codec.cpp`
> 报告日期：2026-12-14

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 被测库 | `monitor_shared`（纯标准库，不依赖 Qt） |
| 构建类型 | Release |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 本次新增 `test_tst_payload_codec` | 11 个 gtest 用例 | 11 | 0 | 100% |
| 全量 CTest 回归 | 7 个测试目标 | 7 | 0 | 100% |

全量回归明细（CTest）：

```
1/7  unit/tst_crc16 ............... Passed
2/7  unit/tst_codec ............... Passed
3/7  unit/tst_sequence ............ Passed
4/7  protocol/tst_frame_codec ..... Passed
5/7  protocol/tst_command_code ..... Passed
6/7  protocol/tst_payload_codec ... Passed
7/7  unit/tst_virtual_source ....... Passed
100% tests passed, 0 tests failed out of 7
```

## 三、逐条用例结果

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-PROTO-PC-001 | `DeviceRoundTrip` | 通过 | Device 十字段（含中英文 UTF-8、枚举、时间戳）序列化后逐字段相等 |
| TC-PROTO-PC-002 | `RecordRoundTrip` | 通过 | Record 七字段（含中文路径、帧数）往返一致 |
| TC-PROTO-PC-003 | `AlertRoundTrip` | 通过 | 标量 / 时间戳 / 消息一致，`type=Detect`、`level=High`、`status=Acked` 枚举原值回读 |
| TC-PROTO-PC-004 | `ConfigRoundTrip` | 通过 | Config 六字段（通道名、帧率、阈值、开关）往返一致 |
| TC-PROTO-PC-005 | `HeartbeatRoundTrip` | 通过 | 心跳 body 的状态 / 帧率 / 告警标志 / 时间戳一致；`deviceId` 不进 body |
| TC-PROTO-PC-006 | `FramePayloadRoundTrip_NonEmpty` | 通过 | 非空 MJPEG 字节段的时间戳、帧序号、长度与内容一致 |
| TC-PROTO-PC-006 | `FramePayloadRoundTrip_Empty` | 通过 | 空字节段解析后字节向量为空，时间戳与序号一致 |
| TC-PROTO-PC-007 | `AckRoundTrip_NonEmptyAndEmpty` | 通过 | 非空 / 空消息两种 ACK，结果码与消息串一致 |
| TC-PROTO-PC-008 | `RegisterAckRoundTrip` | 通过 | 注册应答 deviceId 与结果码往返一致 |
| TC-PROTO-PC-009 | `TruncatedPayload_FailsSafely` | 通过 | 截断末尾 2 字节后解析返回 `false`，不抛异常、不越界 |
| TC-PROTO-PC-010 | `OversizeFramePayload_ReturnsEmpty` | 通过 | 帧长超 `uint16` 上限时返回空向量，不截断、不写超长前缀 |

## 四、覆盖边界（本批不计入测试结论）

- 帧头拼装、CRC 校验、半包 / 粘包 / 篡改丢弃：由 `tst_frame_codec.cpp` 覆盖，本批不重复；
- 网络收发、注册 / 心跳 / 上报的真实链路：后续 Reporter 集成测试以 mock 平台回环覆盖；
- 枚举取值范围合法性校验：本层只做字节回读，不拒绝未知枚举值，范围收敛在业务层判断；
- 字符串长度前缀超过 `uint16` 上限的截断行为：由 `Writer / Reader` 单元用例覆盖。

## 五、结论

`PayloadCodec` 本批约定的结构体与载荷往返（Device / Record / Alert / Config、心跳、帧、ACK、注册应答）、截断安全与帧长越限保护全部验证通过；既有 shared 单元与协议用例无回归。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
