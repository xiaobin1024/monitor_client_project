# Reporter 集成测试用例设计（TC-INT）

> 被测对象：`device_simulator` 的 `Reporter`（`device_simulator/include/device_simulator/reporter.h`）
> 接口契约：`docs/类与接口设计.md` 1.5 `Reporter`；命令码 / 载荷结构见 `shared` 契约第三章、第四章
> 层级前缀：`TC-INT`（进程内本地回环，对端用 `QTcpServer` 桩隔离，不连真实平台、不弹界面、不依赖摄像头外设）
> 执行方式：随 `ctest` 运行，目标 `test_tst_reporter`，用例文件 `tests/integration/tst_reporter.cpp`

## 一、被测行为摘要

`Reporter` 维护一条到平台的 TCP 连接，状态机 `Idle → Connecting → Connected → Registered`：连接建立后发注册帧，收到 `RegisterAck(Ok)` 进入 `Registered` 并启动周期心跳；注册被拒则停在 `Connected`、不启心跳。上行帧由 `Sequence` 生成序号，经 `FrameCodec` 组帧写入 socket；下行字节由 `FrameReassembler` 拆包后按命令码分发。

本批用例在本机起一个 `QTcpServer` 桩（监听 `127.0.0.1:0`，系统分配端口），桩侧同样用 `FrameReassembler` 拆包、缓存完整帧，并按用例回注册应答；Reporter 与桩在同一进程内通过回环 socket 通信。

| 行为 | 被测要点 |
|---|---|
| 连接建立 | `connectTo` 后 socket 连上桩，发 `platformConnected` |
| 注册往返 | 组注册帧发出；桩拆包校验命令码 / 帧头 / 载荷，回 `RegisterAck` |
| 注册结果 | `registered` 信号带回 deviceId 与结果码；成功才进入已注册并启心跳 |
| 周期心跳 | 进入 `Registered` 后按间隔发心跳帧，桩侧可拆出并解析载荷 |
| 上行上报 | `Registered` 态组帧上报帧 / 片段 / 告警；未注册态帧 / 片段不发出，告警入待补发队列 |
| 下行指令 | 收到 `CmdPush` 解析 `Config`，发 `configReceived / commandReceived`，并回 `CmdAck`（seq 回填） |
| 告警应答 | 收到平台告警 ACK 按 `seq` 配对待确认告警，出队并发 `alertSent`；断连期间告警缓存，重注册后补发 |

## 二、用例清单

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-RP-001 | 本地回环连接建立 | 桩 `QTcpServer` 已监听 | ① `Reporter::connectTo(127.0.0.1, 桩端口)`；② 等待 `platformConnected` 信号；③ 等待桩侧 `newConnection` 完成（`peerArrived`） | Reporter 信号触发一次；桩侧 `peer_` 就绪。两侧连接事件各自异步派发，需分别等待，不能靠一端信号顺带等另一端 |
| TC-INT-RP-002 | 注册成功往返 | 已连上桩（RP-001） | ① `registerDevice` 一条设备；② 桩收到注册帧后回 `RegisterAck(Ok, deviceId)`；③ 等待 `registered` 信号 | `registered` 信号 `deviceId` 与回包一致、`resultCode==Ok(0)` |
| TC-INT-RP-003 | 注册被拒不启心跳 | 已连上桩 | ① `registerDevice`；② 桩回 `RegisterAck(NoDevice(1))`；③ 等待 `registered` 信号；④ 在短窗口内观察桩侧收包 | `registered` 信号 `resultCode==NoDevice(1)`；窗口内桩侧收不到心跳帧 |
| TC-INT-RP-004 | 注册帧帧头与载荷字段正确 | 已连上桩，设备 `deviceId=2001, channel=3, fps=15` | ① `registerDevice`；② 桩拆出注册帧，校验帧头 `deviceId/channel/seq` 与载荷解析出的 `Device` | 帧头 `deviceId==2001`、`channel==3`、`seq≥1`（跳过 0）；载荷 `parseDevice` 成功，设备名 / fps / 源类型与录入一致 |
| TC-INT-RP-005 | 注册成功后周期心跳到达 | 桩回包 `RegisterAck(Ok)`，Reporter 已进入 `Registered` | 桩等待第一帧心跳（超时 6s），拆包并解析心跳载荷 | 收到命令码 `Heartbeat` 帧；帧头 `deviceId` 与注册设备一致；载荷 `parseHeartbeat` 成功，状态 / fps / 告警标志字段可读出 |
| TC-INT-RP-006 | 断线复位后重连，旧半包不污染新连接 | 首条连接已注册成功 | ① 桩向 Reporter 写入一帧的前半段字节（半包）；② 桩断开对端，触发 `platformDisconnected`；③ Reporter 重新连接，桩二次接入并回 `RegisterAck(Ok)` | 断线时拆包器半包缓冲、待配对 seq、旧设备号复位；重连后自动重注册帧命令码 / deviceId 正确，注册应答 `Ok`，新连接解析未被旧残字节错位干扰 |
| TC-INT-RP-007 | 帧上报组帧与载荷往返一致 | 已注册进入 `Registered` | ① `sendFrame(deviceId, channel, jpeg, ts, frameSeq)`；② 桩拆出帧并 `parseFramePayload` | 命令码 `FrameReport`；帧头 deviceId / channel 正确；载荷回解出的时间戳、帧序号、帧字节与入参一致 |
| TC-INT-RP-008 | 片段索引上报组帧与载荷往返一致 | 已注册进入 `Registered` | ① `sendSegment(deviceId, channel, record)`；② 桩拆出帧并 `parseRecord` | 命令码 `SegmentReport`；帧头 deviceId / channel 正确；载荷回解出的 recordId / 起止时间 / 文件路径 / 帧数与入参一致 |
| TC-INT-RP-009 | 告警上报组帧与载荷往返一致 | 已注册进入 `Registered` | ① `sendAlert(alert)`；② 桩拆出帧并 `parseAlert` | 命令码 `AlertReport`；帧头 deviceId / channel 正确；载荷回解出的 alarmId / 类型 / 级别 / 时间戳 / 状态 / 描述与入参一致 |
| TC-INT-RP-010 | 未注册态上行被门禁拦截 | 已连上桩但未注册（`Connected` 态） | 依次调 `sendFrame / sendSegment / sendAlert`，短窗口观察桩侧收包 | 帧 / 片段不发出；告警入待补发队列；桩侧窗口内无任何上行帧 |
| TC-INT-RP-011 | CmdPush 下行解析分发并回 ACK | 已注册进入 `Registered` | ① 桩下发一帧 `CmdPush`（`Config` 载荷，seq=7）；② 等待 `configReceived / commandReceived` 信号；③ 观察桩侧回包 | 触发 `configReceived` 与 `commandReceived(seq=7, cmdType=0, cfg)`；桩侧收到 `CmdAck`，seq 回填 7、结果码 Ok |
| TC-INT-RP-012 | CmdPush 载荷非法回 BadParam | 已注册进入 `Registered` | 桩下发载荷不足以解析 `Config` 的 `CmdPush`（seq=9），观察信号与回包 | 不下发配置信号；桩侧收到 `CmdAck`，seq=9、结果码 `BadParam(3)` |
| TC-INT-RP-013 | 告警 ACK 配对出队并触发 alertSent | 已注册进入 `Registered` | ① `sendAlert` 上报告警；② 桩取到 `AlertReport` 记录其 seq；③ 桩回 `CmdAck(seq, Ok)` | 收到 ACK 后按 seq 配对待确认告警，出队并发 `alertSent(alarmId, true)` |
| TC-INT-RP-014 | 未注册期间告警缓存，注册后补发 | 已连上桩但未注册（`Connected` 态） | ① `sendAlert` 入队，短窗口观察桩侧；② 完成注册进入 `Registered`；③ 观察桩侧补发帧 | 未注册期间桩侧无告警帧；注册成功后队列中缓存告警被补发，桩侧收到 `AlertReport`，deviceId 一致 |

## 三、覆盖边界（本批不计入测试结论）

- 断线检测与固定 2s 自动重连定时器的触发时序、断网恢复后的自动重注册全过程：随 `TC-INT` 下一批补；
- `CmdPush` 解析分发、`CmdAck` 应答、告警 ACK 配对出队与断连缓存补发已由 RP-011～014 覆盖；告警 ACK 超时重传（未确认告警的定时重试）归 W6 `ConfigCenter`，本批不做；
- `commandReceived` 的 `cmdType` 目前占位 0，指令类型枚举待 W6 `ConfigCenter` 定义后细化；
- 心跳超时离线判定：属平台侧职责，不在本类覆盖。
