# 录像落盘与回放闭环用例设计（W5：TC-PROTO-PC / TC-INT-GW / TC-UT-RS / TC-INT-RS）

> 被测对象：`shared` 回放载荷编解码、`Gateway` 回放查询解析、`platform_server` 的 `RecordStore` 实时帧累积切段与回放分片下发
> 接口契约：`docs/类与接口设计.md` 2.5 `RecordStore`；回放载荷结构 `monitor::PlaybackSegmentPayload / PlaybackSegmentFrame`，编解码见 `shared` `serializePlaybackQuery / parsePlaybackQuery / serializePlaybackSegment / parsePlaybackSegment`
> 层级前缀：`TC-PROTO-PC` 纯标准库协议字节往返；`TC-INT-GW` 网关集成回环；`TC-UT-RS` 存储单元；`TC-INT-RS` 存储集成回环
> 执行方式：随 `ctest` 运行；协议目标 `test_tst_payload_codec`，网关 `test_tst_gateway`，存储单元 `test_tst_recordstore`，存储回环 `test_tst_recordstore_loop`

## 一、被测行为摘要

W5 打通录像落盘与回放闭环：

- **实时帧累积切段**：`onFrameReported` 按设备 + 通道累积缓冲，主切分时间窗 5s，帧数兜底 120 帧、缓冲字节兜底 256KB，任一到达即落段；切分点只在两帧之间，不拆半帧。
- **残余 flush**：设备离线与平台 `close` 时把未达阈值的缓冲落成尾段；空缓冲不落盘。
- **回放检索与分片下发**：`onPlaybackQueryReceived` 按时间段检索片段，读回帧后按 60KB 上限切 `PlaybackSegment(0x0111)` 分片（单帧不跨片），逐片回查询客户端；无命中回一条空段（`recordId=0`、片内帧数 0）。
- **回放查询解析**：`Gateway` 解析 `PlaybackQuery(0x0110)` 载荷的设备 / 通道 / 起止时间后再分发信号。

| 行为 | 被测要点 |
|---|---|
| 协议往返 | 查询载荷、分片载荷（多帧 / 空段）字节级往返一致；截断解析安全 |
| 网关解析 | 查询帧解析出真实设备 / 通道 / 起止时间，不再占位 0 |
| 缓冲切段 | 帧数兜底、时间窗到达即切段；段内帧数与落盘读回一致 |
| 离线 flush | 未达阈值缓冲离线落成尾段；空缓冲不产生空片段 |
| 回放下发 | 命中片段分片下发，片内帧总数与落盘一致；多片段逐段下发 |
| 空段兜底 | 空库 / 不相交查询回一条空段，供客户端提示"无录像" |
| 分片归组 | 分片头带 `recordId / fragmentIndex / fragmentCount / firstFrameSeq`，客户端可归组排序 |

## 二、用例清单

### 2.1 协议载荷往返（TC-PROTO-PC）

> 纯标准库，不启网络；`Reader` 由载荷字节构造，越界读取返回 `false`。

| 用例编号 | 标题 | 操作步骤 | 预期结果 |
|---|---|---|---|
| TC-PROTO-PC-014 | 回放查询载荷往返 | `serializePlaybackQuery(3001, ch1, 1734150000000, 1734150060000)` 后解析 | 设备 / 通道 / 起止时间逐字段一致 |
| TC-PROTO-PC-015 | 分片多帧往返 | 构造含 2 帧的 `PlaybackSegmentPayload`（分片头 + 片内帧序列）往返 | 分片头字段一致；两帧时间戳 / 序号 / JPEG 字节逐条一致 |
| TC-PROTO-PC-016 | 空段往返 | `frames` 为空、`recordId=0` 的空段往返 | 解析后片内帧数为 0，空段字段保留 |
| TC-PROTO-PC-017 | 分片截断安全 | 完整分片载荷末尾砍掉 5 字节后解析 | 返回 `false`，不抛异常、不越界 |

### 2.2 网关回放查询解析（TC-INT-GW）

> 进程内 `Gateway` 监听 `127.0.0.1:0`，信号槽记录分发结果；主动连接先 `waitForConnected(3000)` 再写帧。

| 用例编号 | 标题 | 操作步骤 | 预期结果 |
|---|---|---|---|
| TC-INT-GW-017 | 回放请求解析并分发 | 客户端发 `PlaybackQuery(0x0110)`（载荷：3001-ch1，区间 [1734150000000, 1734150060000]，seq=24） | `playbackQueryReceived` 信号携带真实 deviceId=3001、channel=1、起止时间与载荷一致，seq=24 |

### 2.3 存储缓冲切段与 flush（TC-UT-RS）

> 不启网络；`QTemporaryDir` 隔离库与帧目录；直接调槽函数累积帧。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-UT-RS-009 | 帧数兜底落段 | 已 `init` | 连续上报 120 帧（ts 递增 1ms，未触时间窗 / 字节上限） | `query` 命中 1 段，`frameCount=120`，`loadFrames` 读回 120 帧 |
| TC-UT-RS-010 | 未达阈值缓冲离线 flush 成尾段 | 已 `init`，已上报 3 帧（未达阈值） | 先断言 `query` 为空；再调 `onDeviceOffline(3001, 2)` | 离线后 `query` 命中 1 段，`frameCount=3` |
| TC-UT-RS-011 | 空缓冲离线不落段 | 已 `init` | 无累积帧，直接调 `onDeviceOffline(3001, 2)` | `query` 为空，不产生空片段 |
| TC-UT-RS-012 | 时间窗到达即切段 | 已 `init` | 上报 ts=1000 一帧；再上报 ts=7000 一帧（间隔 6s）；离线 flush 残余 | 命中 2 段，各 1 帧；跨窗帧另起新段 |

### 2.4 集成回放分片下发（TC-INT-RS）

> 前置共性：进程内 `Gateway + RecordStore` 接线，库 / 帧目录临时隔离；客户端 socket 用 `FrameReassembler` 收包并解析 `0x0111` 载荷。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-RS-003 | 命中片段分片下发，帧总数一致 | 库内落两段（2 帧 + 1 帧） | 客户端发 `PlaybackQuery`（3001-ch1，区间覆盖两段） | 收到 `PlaybackSegment` 分片，片内帧总数 = 3；索引仍为两段 |
| TC-INT-RS-004 | 空库回空段 | 空库 | 客户端发 `PlaybackQuery`（3001-ch1，不限区间） | 收到 1 条空段（`recordId=0`、片内帧数 0）；检索为空 |
| TC-INT-RS-007 | 命中后下发分片且帧与落盘一致 | 库内落一段含 2 帧 | 客户端发 `PlaybackQuery` | 收到分片，片内帧总数 = 2，与落盘帧数一致 |

## 三、覆盖边界（本批不计入测试结论）

- **大帧多片拆分**：60KB 上限的跨片归组在小帧回环中按容量边界验证；超大单帧（超 60KB）不拆片、由编解码层兜底，极端码流留后续联调。
- **分片乱序 / 丢片重传**：本期单线程本地回环，不模拟网络丢包与乱序；补片与重传留客户端联调批次。
- **过期片段自动清理**：不做，库内片段不做淘汰策略。
- **多线程并发读写**：库访问已加互斥保护，并发竞争自检随 `TC-THREAD` 阶段补。
- **三进程真实闭环**：留 `TC-E2E`，真实采集端 / 客户端进程落地后补。
