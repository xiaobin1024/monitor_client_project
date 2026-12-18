# StreamDispatcher 用例设计（TC-UT-DP / TC-INT-DP）

> 被测对象：`platform_server` 的 `StreamDispatcher`（`platform_server/include/platform/dispatcher.h`，命名空间 `platform`）
> 接口契约：`docs/类与接口设计.md` 2.4 `StreamDispatcher`
> 层级前缀：`TC-UT-DP` 纯逻辑单元测试（不启网络、不弹界面）；`TC-INT-DP` 平台集成回环（进程内 Gateway + Dispatcher，mock 对端 socket）
> 执行方式：随 `ctest` 运行；单元目标 `test_tst_dispatcher`（`tests/unit/tst_dispatcher.cpp`），集成目标 `test_tst_dispatcher_loop`（`tests/integration/tst_dispatcher_loop.cpp`）

## 一、被测行为摘要

`StreamDispatcher` 维护通道订阅关系（正向 `deviceId + channel → 订阅者会话`，反向 `会话 → 已订阅通道集合`），把设备上行的实时帧按通道广播给订阅者；多客户端可看同一通道。承接 Gateway 的订阅 / 退订 / 断连 / 帧上报信号；下行经 Gateway `sendToSession` 发 `FrameDispatch(0x0104)`。本批只做实时帧转发，片段落盘 / 索引 / 回放下发归 `RecordStore`。

| 行为 | 被测要点 |
|---|---|
| 订阅登记 | 客户端订阅通道后进入该通道订阅者列表 |
| 去重 | 同一客户端重复订阅同一通道只保留一条，不叠加、不重复下发 |
| 退订 | 退订单通道；退订不存在的订阅为空操作 |
| 断连清理 | 客户端断开一次性退订其全部通道，无悬挂订阅 |
| 隔离 | 按 `deviceId + channel` 严格隔离，跨设备 / 跨通道不串流 |
| 实时转发 | 设备帧到达，只推给该通道订阅者；无订阅者直接丢弃 |
| 下行协议 | `FrameDispatch` 命令码、载荷为帧载荷、`seq` 回填设备帧序号 `frameSeq` |

## 二、用例清单

### 2.1 单元订阅表操作（TC-UT-DP）

> 纯内存订阅表操作，不启网络；下行 Gateway 指针传空，表方法不触发实际下发。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-UT-DP-001 | 订阅登记可查 | 空订阅表 | ① `subscribe(clientA, 3001, 1)`；② `subscribers(3001, 1)` | 列表含 clientA，数量 1 |
| TC-UT-DP-002 | 同客户端同通道重复订阅去重 | clientA 已订阅 (3001,1) | 再次 `subscribe(clientA, 3001, 1)` | `subscribers(3001,1)` 仍为 1 条，不出现重复会话 |
| TC-UT-DP-003 | 退订单通道 | clientA、clientB 均订阅 (3001,1) | `unsubscribe(clientA, 3001, 1)` | 列表剩 clientB；clientA 不再在该通道订阅者中 |
| TC-UT-DP-004 | 退订不存在订阅为空操作 | 空表 | `unsubscribe(clientX, 3001, 1)` | 不崩溃，不创建订阅条目 |
| TC-UT-DP-005 | 退订全部通道 | clientA 订阅 (3001,1)、(3001,2)、(3002,1) | `unsubscribeAll(clientA)` | 三个通道订阅者列表均不含 clientA |
| TC-UT-DP-006 | 多客户端同通道 | 空表 | clientA、clientB、clientC 均订阅 (3001,1) | `subscribers(3001,1)` 含三人，数量 3 |
| TC-UT-DP-007 | 跨通道订阅者互不混淆 | clientA 订 (3001,1)，clientB 订 (3002,2) | 分别查 `subscribers(3001,1)` 与 `subscribers(3002,2)` | 各列只含对应订阅者，不交叉混入 |
| TC-UT-DP-008 | 无订阅者通道查询为空 | 空表 | `subscribers(3001,1)` | 返回空列表，不崩溃 |

### 2.2 集成信号承接与实时帧转发（TC-INT-DP）

> 前置共性：进程内构造 `Gateway` 监听 `127.0.0.1:0`（系统分配端口），Gateway 信号接线到 Dispatcher 槽；主动连接 socket 先 `waitForConnected(3000)` 再写帧。订阅关系通过 `subscribers(...)` 观察；下行帧在各客户端 socket 用 `FrameReassembler` 收包解帧。设备帧载荷用 `serializeFramePayload(ts, frameSeq, jpeg)`。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-DP-001 | 订阅后设备帧只推订阅者 | 客户端 A 订阅 (3001,1)，客户端 B 未订阅 | 设备连接注册 3001 后上报一帧 (3001,1) | A 收到 `FrameDispatch`；B 收不到该帧 |
| TC-INT-DP-002 | 多客户端同通道均收到帧 | A、B 均订阅 (3001,1) | 设备上报一帧 (3001,1) | A、B 各自收到一条 `FrameDispatch`，载荷一致 |
| TC-INT-DP-003 | 未订阅客户端收不到帧 | 无任何订阅 | 设备上报一帧 (3001,1) | 所有客户端 socket 无 `FrameDispatch` |
| TC-INT-DP-004 | 跨通道不串流 | A 订阅 (3001,1)；设备 3002 通道 2 上报帧 | 分别核对 A 的 socket 与设备 3002 连接 | A 收不到 (3002,2) 的帧；跨设备 / 跨通道不串流 |
| TC-INT-DP-005 | 退订后不再收帧 | A 订阅 (3001,1) | ① 发 `Unsubscribe(3001,1)`；② 设备再上报一帧 | 退订后 A 不再收到后续帧 |
| TC-INT-DP-006 | 客户端断连退订全部通道 | A 订阅 (3001,1)、(3001,2) | 关闭 A 的连接；设备分别向两通道上报帧 | 断连后 A 两侧均收不到帧；无悬挂订阅向已断开会话写帧 |
| TC-INT-DP-007 | 下行帧命令码 / 载荷 / seq 回填 | A 订阅 (3001,1) | 设备上报一帧（`frameSeq=7`，JPEG 16 字节） | A 收到 `FrameDispatch(0x0104)`；载荷解析出帧序号 7、JPEG 16 字节；帧头 `seq==7`（回填设备帧序号） |
| TC-INT-DP-008 | 无订阅者设备帧丢弃 | 设备在线，无订阅 | 设备上报一帧 | 不产生任何下行帧；进程不崩溃 |
| TC-INT-DP-009 | 重复订阅不重复下发 | A 重复订阅 (3001,1) 两次 | 设备上报一帧 | A 只收到一条 `FrameDispatch`，不重复 |
| TC-INT-DP-010 | 同设备多通道分别订阅 | A 订 (3001,1)，B 订 (3001,2) | 设备分别向通道 1、通道 2 各上报一帧 | A 只收通道 1 的帧，B 只收通道 2 的帧，各自帧号对应正确 |

## 三、覆盖边界（本批不计入测试结论）

- **片段落盘 / 索引 / 回放下发**：归 `RecordStore`，`PlaybackSegment(0x0111)` 不在本批验证。
- **订阅合法性校验**：订阅不存在 / 离线设备本批静默忽略，不回错误码；待接 `DeviceRegistry` 后补校验与错误应答。
- **订阅 ACK / 最近帧补偿**：本批不做；新订阅者只推订阅之后新到的帧。
- **多线程并发读写**：订阅表已加互斥锁，并发竞争自检随 `TC-THREAD` 阶段补。
- **帧限速 / 丢帧重传 / 关键帧请求**：归后续媒体流优化批次。
- **告警流转、录像检索、配置配对**：归 `AlertCenter / RecordStore / ConfigCenter`，本批不接。
- **三进程真实闭环**：留 `TC-E2E`，平台进程与客户端落地后补。
