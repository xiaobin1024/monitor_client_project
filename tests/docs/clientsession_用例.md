# ClientSession 集成测试用例设计（TC-INT-CSES）

> 被测对象：`monitor_client` 的 `ClientSession`（`monitor_client/include/client/clientsession.h`，命名空间 `client`）
> 接口契约：`docs/类与接口设计.md` 3.1 `ClientSession`（网络接入层）
> 层级前缀：`TC-INT-CSES`（进程内本地回环，对端用 `QTcpServer` 桩隔离，不连真实平台、不弹界面）
> 执行方式：随 `ctest` 运行，目标 `test_tst_clientsession`，用例文件 `tests/integration/tst_clientsession.cpp`

## 一、被测行为摘要

`ClientSession` 是客户端网络接入层：主动连接平台，内部自建 socket 并持有拆包器，接收字节流拆成完整帧后以 `frameReceived` 信号上交协议层；对外提供按契约组帧发送。本类不做业务判断（目录 / 订阅 / 回放 / 告警 / 配置解析均不在此）。与平台 `platform::Session` 的差异：Session 被动接管 accept 连接、定型角色 / 绑定设备 / 记活跃时间；本类主动出站连接，本身即 Client，不做角色判定与心跳超时扫描。

测试在进程内起一个 `QTcpServer` 桩（监听 `127.0.0.1:0`，系统分配端口），`ClientSession` 主动连到桩侧监听端口；桩侧 accepted 的 socket 既负责向 `ClientSession` 下发字节（模拟平台下行），也用 `FrameReassembler` 缓存 `ClientSession.send` 发出的帧（模拟平台收包）。

| 行为 | 被测要点 |
|---|---|
| 连接建立 | `connectTo` 后触发 `connected`，`isConnected()==true`，对端地址 / 端口可取 |
| 下行单帧上交 | 一帧合法完整帧到达，触发一次 `frameReceived`，帧头与载荷字段与写入一致 |
| 粘包拆分 | 一次写入拼接的两帧，拆成两条 `frameReceived`，次序与字段正确 |
| 半包续包 | 先写半帧不出信号；补全后解出一条完整帧 |
| 组帧上行 | `send` 按契约组帧写出，桩侧收到完整帧，命令码 / 帧头 / 载荷一致 |
| 主动断开 | `disconnectFrom()` 触发 `disconnected`，连接状态复位 |
| 对端异常断开 | 桩侧关闭连接，客户端收到 `disconnected`，连接状态复位 |
| 未连接发包 | 未发起连接时 `send` 为空操作，不崩溃、不写缓冲，状态与对端信息保持空 |

## 二、用例清单

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-CSES-001 | 主动连接建立与初始状态 | 桩已监听 | ① `session.connectTo(127.0.0.1, port)`；② 等待 `connected`；③ 读取 `isConnected/peerAddress/peerPort` | `isConnected()==true`；对端地址非空；`peerPort()!=0` |
| TC-INT-CSES-002 | 下行完整帧上交字段一致 | 已连接（CSES-001 状态） | ① 桩侧组一条 `DeviceListResp` 帧（deviceId=1001、channel=2、seq=11、3 字节载荷）写入；② 等待 `frameReceived` | 触发一次；`cmd/deviceId/channel/seq` 与写入一致；载荷字节与写入一致 |
| TC-INT-CSES-003 | 粘包拆分为两帧 | 已连接 | ① 组两条帧（`DeviceListResp` seq=21、`FrameDispatch` seq=22）拼接成一段字节一次写入；② 等待两条 `frameReceived` | 先后收到两条；命令码、deviceId、channel、seq 次序与写入一致 |
| TC-INT-CSES-004 | 半包补齐后出帧 | 已连接 | ① 取一条完整帧的前半段写入；② 短窗口内观察信号；③ 补写剩余后半段；④ 等待信号 | 补全前无 `frameReceived`；补全后解出一条完整帧，命令码 / seq 与原帧一致 |
| TC-INT-CSES-005 | send 组帧上行被桩侧收到 | 已连接 | ① `session.send(DeviceListQuery, 0, 0, 41, 4 字节载荷)`；② 桩侧 `FrameReassembler` 取完整帧 | 桩侧收到一条 `DeviceListQuery`；帧头 deviceId/channel/seq 正确；载荷回解与入参一致 |
| TC-INT-CSES-006 | 主动断开触发 disconnected 并复位 | 已连接 | ① 接 `disconnected` 信号；② `session.disconnectFrom()`；③ 等待断开；④ 读取 `isConnected` | `disconnected` 触发一次；`isConnected()==false` |
| TC-INT-CSES-007 | 对端异常断开收到 disconnected | 已连接 | ① 接 `disconnected` 信号；② 桩侧关闭 peer 连接；③ 等待断开；④ 读取 `isConnected` | `disconnected` 触发一次；`isConnected()==false` |
| TC-INT-CSES-008 | 未连接时 send 为空操作 | 未发起连接 | ① 不连接，直接 `send(DeviceListQuery, 1001, 1, 51, 1 字节载荷)`；② 读取连接状态与对端信息 | 不崩溃、不写 socket；`isConnected()==false`；`peerAddress` 为空、`peerPort()==0` |

## 三、覆盖边界（本批不计入测试结论）

- 按命令码解析下行载荷、上行组载荷、序号器分配、请求—应答配对：归后续 `ClientProtocol` 批次；
- 目录 / 告警 / 片段 / 选中态本地镜像：归 `ClientStore`；
- 断线自动重连、心跳保活：本期不实现，留后续批次；
- 独立收包线程隔离、跨线程信号槽：留 W7 线程自检阶段；
- 三进程真实闭环（采集端 ↔ platform_server ↔ monitor_client）：留 `TC-E2E`。
