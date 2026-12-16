# Session 集成测试用例设计（TC-INT-SES）

> 被测对象：`platform_server` 的 `Session`（`platform_server/include/platform/session.h`，命名空间 `platform`）
> 接口契约：`docs/类与接口设计.md` 2.1 `Session`（连接包装）
> 层级前缀：`TC-INT-SES`（进程内本地回环，对端用 `QTcpServer` 桩隔离，不连真实采集端 / 客户端、不弹界面）
> 执行方式：随 `ctest` 运行，目标 `test_tst_session`，用例文件 `tests/integration/tst_session.cpp`

## 一、被测行为摘要

`Session` 包装一条已 `accept` 的 TCP 连接：持有 socket 与拆包器，接收字节流并拆成完整帧后以 `frameReceived` 信号上交 Gateway；对外提供按契约组帧发送；记录会话角色、绑定设备号、最后活跃时间。本批只验证单连接的收发、拆包与状态字段，**不覆盖**会话表管理、角色命令码定型、心跳超时扫描（归后续 `Gateway` 批次）。

测试在进程内起一个 `QTcpServer` 桩（监听 `127.0.0.1:0`，系统分配端口），桩 `accept` 出的 socket 交给 `Session` 接管；桩侧既负责向 `Session` 下发字节（模拟对端上行），也用 `FrameReassembler` 缓存 `Session.send` 发出的帧（模拟 Gateway / 对端收包）。

| 行为 | 被测要点 |
|---|---|
| 连接接管 | 构造即接管 socket；初始角色 `Unknown`、未绑定设备号、处于已连接；会话号自增可取 |
| 单帧上交 | 一帧合法完整帧到达，触发一次 `frameReceived`，帧头与载荷字段与写入一致，信号带回本 Session 指针 |
| 粘包拆分 | 一次写入拼接的两帧，拆成两条 `frameReceived`，次序与字段正确 |
| 半包续包 | 先写半帧不出信号；补全后解出一条完整帧 |
| 坏帧丢弃 | CRC / 魔数非法帧被丢弃、不发信号；其后的好帧仍可正常解出 |
| 组帧上行 | `send` 按契约组帧写出，桩侧收到完整帧，命令码 / 帧头 / 载荷一致 |
| 角色与设备号 | `setRole/bindDevice` 后状态可取；初始为 `Unknown` / `SEQ_INVALID(0)` |
| 活跃时间 | `touch` 刷新最后活跃时间戳，取值单调不减 |
| 断开清理 | 对端关闭触发 `closed`，`isConnected()==false`；半包缓冲随连接复位 |

## 二、用例清单

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-SES-001 | 接管连接与初始状态 | 桩已监听；桩侧 accept 出 socket | ① 用该 socket 构造 `Session`；② 读取 `role/deviceId/isConnected/sessionId/peerAddress/peerPort` | `role()==SessionRole::Unknown`；`deviceId()==SEQ_INVALID(0)`；`isConnected()==true`；`sessionId()!=0`；对端地址 / 端口可取 |
| TC-INT-SES-002 | 完整帧上交信号字段一致 | 已构造 Session（SES-001 状态） | ① 桩侧组一条 `DeviceRegister` 帧（deviceId=3001、channel=1、seq=5、Device 载荷）写入；② 等待 `frameReceived` 信号 | 触发一次；`cmd/deviceId/channel/seq` 与写入一致；载荷可 `parseDevice` 成功；信号末参 Session 指针即本对象 |
| TC-INT-SES-003 | 粘包拆分为两帧 | 已构造 Session | ① 组两条帧（`Heartbeat` seq=6、`FrameReport` seq=7）拼接成一段字节一次写入；② 等待两条 `frameReceived` | 先后收到两条；命令码、deviceId、channel、seq 次序与写入一致；载荷均非空 |
| TC-INT-SES-004 | 半包补齐后出帧 | 已构造 Session | ① 取一条完整帧的前半段写入；② 短窗口内观察信号；③ 补写剩余后半段；④ 等待信号 | 补全前无 `frameReceived`；补全后解出一条完整帧，字段与原帧一致 |
| TC-INT-SES-005 | 坏帧丢弃不污染后续好帧 | 已构造 Session | ① 写入一段 CRC 被篡改的非法帧；② 短窗口观察信号；③ 再写一条合法 `Heartbeat` 帧；④ 等待信号 | 坏帧不触发信号；其后好帧正常解出一条，命令码 / 帧头正确 |
| TC-INT-SES-006 | send 组帧上行被桩侧收到 | 已构造 Session | ① `session.send(FrameReport, 3001, 1, 8, 帧载荷)`；② 桩侧 `FrameReassembler` 取完整帧 | 桩侧收到一条 `FrameReport`；帧头 deviceId/channel/seq 正确；载荷回解与入参一致 |
| TC-INT-SES-007 | 角色与设备号绑定 | 已构造 Session | ① 初始读取 `role/deviceId`；② `setRole(SessionRole::Device)`；③ `bindDevice(3001)`；④ 再次读取 | 初始 `Unknown` / `0`；绑定后 `role()==Device`、`deviceId()==3001` |
| TC-INT-SES-008 | touch 刷新活跃时间 | 已构造 Session | ① 记录 `lastActiveTs()`；② 短暂等待后 `touch()`；③ 再读 `lastActiveTs()` | 刷新后 `lastActiveTs()` 不小于刷新前 |
| TC-INT-SES-009 | 断开触发 closed 并复位缓冲 | 已构造 Session，先注入一段半包字节 | ① 桩侧关闭对端连接；② 等待 `closed` 信号；③ 读取 `isConnected`；④ 断开后再向该 socket 写入字节观察 | `closed` 触发一次；`isConnected()==false`；断开后无新的 `frameReceived`；半包缓冲随连接复位，不向新连接泄漏 |

## 三、覆盖边界（本批不计入测试结论）

- 多会话接入、会话表登记 / 清理、首帧命令码角色定型、心跳超时离线判定、按命令码分发业务信号：归后续 `Gateway` 批次；
- 目录落表、帧分发、告警流转、配置下发：归 `DeviceRegistry / StreamDispatcher / AlertCenter / ConfigCenter`；
- 独立收包线程隔离、跨线程信号槽：留 W7 线程自检阶段；
- 三进程真实闭环（采集端 ↔ platform_server ↔ monitor_client）：留 `TC-E2E`，平台进程落地后补。
