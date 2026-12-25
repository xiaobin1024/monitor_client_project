# ClientProtocol 集成测试用例设计（TC-INT-CPROTO）

> 被测对象：`monitor_client` 的 `ClientProtocol`（`monitor_client/include/client/clientprotocol.h`，命名空间 `client`）
> 接口契约：`docs/类与接口设计.md` 3.2 `ClientProtocol`（协议适配层）
> 层级前缀：`TC-INT-CPROTO`（进程内本地回环，对端用 `QTcpServer` 桩隔离，不连真实平台、不弹界面）
> 执行方式：随 `ctest` 运行，目标 `test_tst_clientprotocol`，用例文件 `tests/integration/tst_clientprotocol.cpp`

## 一、被测行为摘要

`ClientProtocol` 是客户端协议适配层：承接 `ClientSession::frameReceived`，按命令码经 `PayloadCodec` 解析下行载荷为结构化信号；上行请求组载荷、经内部序号器分配 `seq` 后交 `ClientSession::send`；维护请求—应答轻量配对表。本类不持 UI、不存持久状态镜像。

测试在进程内起一个 `QTcpServer` 桩（监听 `127.0.0.1:0`，系统分配端口）：`ClientSession` 主动连桩，`ClientProtocol` 包在 `ClientSession` 外层。桩侧下发已组好的下行帧，断言协议层解析出的结构化信号；调用上行方法后从桩侧回收帧，断言命令码 / 帧头 / 载荷与配对表状态。

配对表口径：仅目录查询、回放请求、配置下发三类登记待配对；订阅 / 退订 / 告警确认无需应答，不进表。配对表不挂超时定时器、不做重发，断线清空并复位序号器。

| 行为 | 被测要点 |
|---|---|
| 目录应答解析 | `0x0101` 载荷解出设备列表，逐台字段一致 |
| 实时帧解析 | `0x0104` 解出时间戳 / 帧序号 / JPEG 字节 |
| 回放分片解析 | `0x0111` 解出分片头与片内帧序列 |
| 告警下发解析 | `0x0112` 解出 Alert 结构 |
| 配置应答解析 | `0x0122` 解出结果码 / 消息与帧头字段 |
| 坏载荷丢弃 | 载荷截断解析失败，不发对应信号、不崩溃 |
| 目录查询上行 | `0x0100` 空帧，分配序号，登记配对 |
| 订阅 / 退订上行 | `0x0102/0x0103` 无载荷、目标走帧头，不登记配对 |
| 回放请求上行 | `0x0110` 载荷可解出设备 / 通道 / 起止时间，登记配对 |
| 告警确认上行 | `0x0113` 载荷解出 alarmId / 状态，不登记配对 |
| 配置下发上行 | `0x0120` 载荷解出 Config，登记配对 |
| 配对出队 | 应答回填 seq 后对应待配对条目出队 |
| 断线复位 | 断开后序号器复位、配对表清空 |

## 二、用例清单

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-CPROTO-001 | 目录应答解析为设备列表 | 桩已监听、已连接 | ① 桩侧组 `DeviceListResp` 帧（`serializeDeviceList` 一台设备，seq=11）写入；② 等待 `deviceListReceived` | 触发一次；设备数 1；deviceId / 名称 / fps 与样例一致 |
| TC-INT-CPROTO-002 | 实时帧解析出时间戳 / 序号 / JPEG | 已连接 | ① 桩侧组 `FrameDispatch` 帧（`serializeFramePayload`，ts=…789、frameSeq=42、6 字节 JPEG）写入；② 等待 `frameDispatchReceived` | 触发一次；deviceId/channel/ts/frameSeq 正确；JPEG 字节与写入一致 |
| TC-INT-CPROTO-003 | 回放分片解析为结构化载荷 | 已连接 | ① 桩侧组 `PlaybackSegment` 帧（一片 1 帧）写入；② 等待 `playbackSegmentReceived` | 触发一次；recordId / fragmentIndex / fragmentCount 正确；片内帧 frameSeq 一致 |
| TC-INT-CPROTO-004 | 告警下发解析为 Alert | 已连接 | ① 桩侧组 `AlertDispatch` 帧（`serializeAlert`）写入；② 等待 `alertReceived` | 触发一次；alarmId / deviceId / 状态 / 消息与样例一致 |
| TC-INT-CPROTO-005 | 配置应答解析结果码 / 消息 / 帧头 | 已连接 | ① 桩侧组 `ConfigAck` 帧（`serializeAck(Ok, "ok")`，帧头 deviceId=1001、channel=2、seq=77）写入；② 等待 `configAckReceived` | 触发一次；deviceId/channel/resultCode/message/seq 与写入一致 |
| TC-INT-CPROTO-006 | 截断载荷解析失败被丢弃 | 已连接 | ① 取目录应答完整载荷去掉末尾 2 字节，组 `DeviceListResp` 帧写入；② 短窗口观察各下行信号 | 目录 / 告警信号均不触发；不崩溃 |
| TC-INT-CPROTO-007 | 目录查询上行并登记配对 | 已连接 | ① `protocol.queryDeviceList()`；② 桩侧回收上行帧 | 收到一条 `DeviceListQuery`；载荷为空；seq 非 0；`pendingCount()==1` |
| TC-INT-CPROTO-008 | 订阅 / 退订上行不登记配对 | 已连接 | ① `subscribe(1001,2)`；② `unsubscribe(1001,2)`；③ 桩侧回收两帧 | 依次收到 `Subscribe` / `Unsubscribe`；帧头 deviceId/channel 正确；载荷均为空；`pendingCount()==0` |
| TC-INT-CPROTO-009 | 回放请求上行载荷可回解 | 已连接 | ① `queryPlayback(1001,2,start,end)`；② 桩侧回收帧并 `parsePlaybackQuery` 回解 | 收到 `PlaybackQuery`；回解出 deviceId/channel/起止时间一致；`pendingCount()==1` |
| TC-INT-CPROTO-010 | 告警确认上行不登记配对 | 已连接 | ① `ackAlert(9001, Acked)`；② 桩侧回收帧并 `parseAlertAck` 回解 | 收到 `AlertAck`；回解 alarmId=9001、status=Acked；`pendingCount()==0` |
| TC-INT-CPROTO-011 | 配置下发上行载荷可回解 | 已连接 | ① `applyConfig(1001, 样例 Config)`；② 桩侧回收帧并 `parseConfig` 回解 | 收到 `ConfigApply`；帧头 deviceId=1001；回解 fps/threshold 一致；`pendingCount()==1` |
| TC-INT-CPROTO-012 | 应答回填 seq 后配对条目出队 | 已连接，已发目录查询 | ① 回收目录查询上行帧取其 seq；② 桩侧按该 seq 回 `DeviceListResp`（空列表）；③ 等待 `deviceListReceived` | 收到应答后 `pendingCount()==0` |
| TC-INT-CPROTO-013 | 断线后配对表与序号复位 | 已连接，已发目录查询 | ① 确认 `pendingCount()==1`；② 桩侧关闭 peer；③ 等待断开；④ 读取 `pendingCount` | 断开后 `pendingCount()==0`；序号器随连接复位（下一条连接序号重新起） |

## 三、覆盖边界（本批不计入测试结论）

- 目录 / 告警 / 片段 / 订阅态 / 选中态本地只读镜像：归 `ClientStore`；
- 面板展示与交互（目录列表、宫格、回放时间轴、告警列表、配置面板）：归 UI 层；
- 装配层统一接线、`main` 入口构造：归 `ClientAssembly`；
- 配对请求超时判定、失败回退、断线自动重连：本期不实现，留后续批次；
- 独立收包线程隔离、跨线程信号槽：留 W7 线程自检阶段；
- 三进程真实闭环（采集端 ↔ platform_server ↔ monitor_client）：留 `TC-E2E`。
