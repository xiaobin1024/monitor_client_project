# Gateway 集成测试用例设计（TC-INT-GW）

> 被测对象：`platform_server` 的 `Gateway`（`platform_server/include/platform/gateway.h`，命名空间 `platform`）
> 接口契约：`docs/类与接口设计.md` 2.2 `Gateway`（接入网关）
> 层级前缀：`TC-INT-GW`（进程内本地回环，对端用多条主动连接 socket 隔离，不连真实采集端 / 客户端、不弹界面）
> 执行方式：随 `ctest` 运行，目标 `test_tst_gateway`，用例文件 `tests/integration/tst_gateway.cpp`

## 一、被测行为摘要

`Gateway` 内部持有一个 `QTcpServer`，每条接入连接包装为一个 `Session`；按首帧命令码定型角色，维护两张索引：设备会话 `deviceId → Session*`、客户端会话 `Session*` 列表；周期扫描设备会话心跳超时；在 `frameReceived` 槽内按角色 + 命令码解析载荷后分发为上层信号。本批验证**多连接并发接入下平台能否正确接收、定型、索引与定向分发**，不验证目录落表、订阅转发、告警状态流转与配置重发（归后续模块）。

测试在进程内起一个 `Gateway`，监听 `127.0.0.1:0`（系统分配端口）；用多条 `QTcpSocket` 主动连接模拟采集端 / 客户端，每条连接按角色组帧写入；`Gateway` 的各业务信号用 lambda 收集到结构体向量，断言来源 `Session*` 与帧头 / 载荷字段。连接建立沿用 Session 批次经验：主动连接方 `connectToHost` 后先 `waitForConnected` 再写入，避免字节排在握手前队列。

| 行为 | 被测要点 |
|---|---|
| 监听接入 | `listen` 成功；每接入一条连接生成独立 `Session`；未发首帧时角色 `Unknown` |
| 多设备并发登记 | 多个设备连接分别注册，按 `deviceId` 命中对应会话，互不串号 |
| 多客户端并发登记 | 多个客户端连接定型为 Client，进入客户端列表，数量正确 |
| 混合角色并发 | 设备 + 客户端同时接入，两张索引各自正确 |
| 角色定型 | 设备命令码 → Device；客户端命令码 → Client；未识别保持 Unknown |
| 设备侧分发 | 注册 / 心跳 / 帧上报 / 片段 / 告警分别触发对应信号，字段一致 |
| 客户端侧分发 | 目录查询 / 订阅 / 退订 / 回放 / 告警确认 / 配置申请分别触发对应信号 |
| 多连接隔离 | 交替上报时信号带来源会话指针与正确 deviceId，不错配、不串号 |
| 定向下行 | `sendToDevice` 命中在线设备并写出；未注册设备返回 false |
| 断连清理 | 设备断开发离线 + 关闭信号；客户端断开发断开 + 关闭信号；索引移除 |
| 超时扫描 | 活跃设备 / 客户端不被误踢；超时判定路径按本批边界说明处理 |
| 停止 | `stop` 关闭全部会话并清空索引 |

## 二、用例清单

### 2.1 监听接入与多连接登记

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-GW-001 | 监听成功与单连接初始状态 | 已构造 `Gateway`，未监听 | ① `listen(LocalHost, 0)`；② 一条 socket 主动连接；③ 等待接入完成；④ 读取 `sessionCount` 与该会话角色 | `listen` 返回 true；接入后会话在首帧前保持 `role()==Unknown`，暂不进入设备表 / 客户端列表（`sessionCount()==0`），不产生业务信号 |
| TC-INT-GW-002 | 多设备并发接入并按号登记 | `Gateway` 已监听 | ① 起 N=3 条设备连接；② 各自发 `DeviceRegister`（deviceId 分别 3001/3002/3003，载荷 Device）；③ 等待注册信号；④ `deviceSession(id)` 逐条查询 | 三条均定型 Device；`deviceSession(3001/3002/3003)` 分别命中对应会话；`sessionCount()==3`；设备表无错号 |
| TC-INT-GW-003 | 多客户端并发接入并登记列表 | `Gateway` 已监听 | ① 起 M=3 条客户端连接；② 各自发 `DeviceListQuery`（不同 seq）；③ 等待查询信号；④ 读取 `clientSessions()` | 三条均定型 Client；`clientSessions().size()==3`；`sessionCount()==3` |
| TC-INT-GW-004 | 设备 + 客户端混合并发接入 | `Gateway` 已监听 | ① 同时起 2 条设备连接（发注册帧）与 3 条客户端连接（发目录查询）；② 等待两侧信号齐备；③ 读取两张索引 | 设备表 2 条、客户端列表 3 条；`deviceSession` 命中设备、`clientSessions` 含客户端；总数 5 |

### 2.2 角色定型

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-GW-005 | 设备命令码定型为 Device | 一条已接入连接 | 发送 `Heartbeat`（或 `FrameReport`）帧；读取会话角色 | 会话 `role()==Device`，并进入设备索引 |
| TC-INT-GW-006 | 客户端命令码定型为 Client | 一条已接入连接 | 发送 `Subscribe`（或 `DeviceListQuery`）帧；读取会话角色 | 会话 `role()==Client`，并进入客户端列表 |
| TC-INT-GW-007 | 未识别命令码保持 Unknown | 一条已接入连接 | 发送一个未在枚举内的命令码（如 0x0999）合法帧；读取角色与业务信号计数 | 角色仍为 `Unknown`；不产生任何业务分发信号；进程不崩溃 |

### 2.3 设备侧帧分发

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-GW-008 | 注册帧分发并绑定设备号 | 设备连接已接入 | 发 `DeviceRegister`（deviceId=3001，Device 载荷）；收集 `deviceRegistered` 信号 | 信号触发一次，带回 `Session*` 与解析出的 `Device`；会话 `deviceId()==3001`；`deviceSession(3001)` 命中 |
| TC-INT-GW-009 | 心跳帧分发 | 设备已注册 | 发 `Heartbeat`（deviceId=3001，心跳载荷）；收集 `deviceHeartbeat` | 信号带回 deviceId=3001 与解析出的 `Device`；会话活跃时间已刷新 |
| TC-INT-GW-010 | 帧上报分发 | 设备已注册 | 发 `FrameReport`（deviceId=3001、channel=1、时间戳、帧序号、JPEG 字节）；收集 `deviceFrameReported` | 信号带回 deviceId/channel/ts/frameSeq/JPEG 字节，与写入一致；JPEG 长度与内容一致 |
| TC-INT-GW-011 | 片段上报分发 | 设备已注册 | 发 `SegmentReport`（Record 载荷）；收集 `deviceSegmentReported` | 信号带回解析出的 `Record`，recordId/deviceId/起止时间/路径/帧数一致 |
| TC-INT-GW-012 | 告警上报分发 | 设备已注册 | 发 `AlertReport`（Alert 载荷）；收集 `alertReported` | 信号带回解析出的 `Alert`，alarmId/deviceId/类型/级别/时间戳/描述一致 |
| TC-INT-GW-013 | 坏载荷帧丢弃不发信号 | 设备已注册 | 帧头合法但载荷字节按非法构造（长度 / 越界）；等待窗口；核对各设备信号计数 | 对应业务信号均未触发；`Session` 与 `Gateway` 状态正常，进程不崩溃 |

### 2.4 客户端侧帧分发

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-GW-014 | 目录查询分发 | 客户端连接已接入 | 发 `DeviceListQuery`（seq=21）；收集 `deviceListQueryReceived` | 信号带回 `Session*` 与 seq=21 |
| TC-INT-GW-015 | 订阅请求分发 | 客户端已定型 | 发 `Subscribe`（deviceId=3001、channel=1、seq=22）；收集 `subscribeRequested` | 信号带回 deviceId/channel/seq，与写入一致 |
| TC-INT-GW-016 | 退订请求分发 | 客户端已定型 | 发 `Unsubscribe`（deviceId=3001、channel=1、seq=23）；收集 `unsubscribeRequested` | 信号带回 deviceId/channel/seq，与写入一致 |
| TC-INT-GW-017 | 回放请求分发 | 客户端已定型 | 发 `PlaybackQuery`（deviceId=3001、channel=1、seq=24）；收集 `playbackQueryReceived` | 信号带回 deviceId/channel/seq；起止时间戳按本批口径占位 0（载荷时间戳解析留 W7） |
| TC-INT-GW-018 | 告警确认分发 | 客户端已定型 | 发 `AlertAck`（seq=25）；收集 `alertAckReceived` | 信号带回 seq=25；alarmId 按本批口径占位 0 |
| TC-INT-GW-019 | 配置申请分发 | 客户端已定型 | 发 `ConfigApply`（Config 载荷）；收集 `configApplyReceived` | 信号带回 deviceId 与解析出的 `Config`，fps/阈值/开关一致 |

### 2.5 多连接隔离与定向下行

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-GW-020 | 多设备交替上报互不串号 | 设备 A(3001)、B(3002) 均已注册 | 两条连接交替各发若干心跳 / 帧上报；收集全部设备信号；逐条核对 `Session*` 与 deviceId | 每条信号来源会话与 deviceId 严格对应；无 A 的帧挂到 B 会话、无 deviceId 错配 |
| TC-INT-GW-021 | 定向下行命中在线设备，未注册返回 false | 设备 3001 已在线，3099 未注册 | ① `sendToDevice(3001, CmdPush, 1, 1, 载荷)`，核对设备侧收到；② `sendToDevice(3099, ...)`；核对返回值 | ① 在线设备会话侧收到完整帧，帧头一致；② 未注册设备返回 `false`，不产生空写 |

### 2.6 断连清理与离线

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-GW-022 | 设备异常断开清理 | 设备 3001 已在线 | ① 关闭该设备连接；② 等待 `sessionClosed`；③ `deviceSession(3001)` 复查 | 依次触发 `deviceOffline(3001, reason=2)` 与 `sessionClosed`；设备表移除该会话，复查返回 `nullptr` |
| TC-INT-GW-023 | 客户端断开清理 | 客户端已接入 | ① 关闭该客户端连接；② 等待 `sessionClosed`；③ 复查 `clientSessions()` | 触发 `clientDisconnected` 与 `sessionClosed`；客户端列表移除该会话 |
| TC-INT-GW-024 | 活跃设备 / 客户端不被超时扫描误踢 | 1 台活跃设备 + 1 个客户端已接入 | 等待至少一个扫描周期；期间不发新帧；复查两索引与会话状态 | 活跃设备不被判离线、不被关闭；客户端不参与超时判定、不被踢；`sessionCount` 不变 |
| TC-INT-GW-025 | 停止网关关闭全部会话 | 2 设备 + 2 客户端已接入 | 调用 `stop()`；复查索引与会话状态 | 全部会话关闭；`sessionCount()==0`；设备表与客户端列表清空 |

## 三、覆盖边界（本批不计入测试结论）

- **真正心跳超时踢线**：阈值固定 `HEARTBEAT_TIMEOUT_MS=15000`，自动化长等待会拖慢全量；本批仅由 GW-024 验证"活跃会话不被误踢、客户端不参与超时"。超时判定路径（`now - lastActiveTs > 阈值` → `deviceOffline(reason=1)` → 关闭会话）按代码走读核对，后续如需自动化，可把超时阈值 / 时钟做成测试可注入；
- 同设备号重连覆盖、旧会话置换：属边界重连场景，随 DeviceRegistry 批次结合目录表一并验证；
- 目录落表、订阅通道转发、告警状态流转、配置重发与 ACK 配对：归 `DeviceRegistry / StreamDispatcher / AlertCenter / ConfigCenter`，本批只把帧分发到信号；
- 客户端侧目录 / 订阅 / 回放的载荷字段序列化结构，在对应模块落地 `PayloadCodec` 后补齐；
- 独立收包线程隔离、跨线程信号槽：留 W7 线程自检阶段；
- 三进程真实闭环（采集端 ↔ platform_server ↔ monitor_client）：留 `TC-E2E`，平台进程落地后补。
