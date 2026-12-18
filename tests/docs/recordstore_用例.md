# RecordStore 用例设计（TC-UT-RS / TC-INT-RS）

> 被测对象：`platform_server` 的 `RecordStore`（`platform_server/include/platform/recordstore.h`，命名空间 `platform`）
> 接口契约：`docs/类与接口设计.md` 2.5 `RecordStore`；片段索引结构 `monitor::Record` 与载荷编解码见 `shared` `serializeRecord / parseRecord`
> 层级前缀：`TC-UT-RS` 纯逻辑单元测试（不启网络，临时目录落库落帧）；`TC-INT-RS` 平台集成回环（进程内 Gateway + RecordStore，mock 对端 socket）
> 执行方式：随 `ctest` 运行；单元目标 `test_tst_recordstore`（`tests/unit/tst_recordstore.cpp`），集成目标 `test_tst_recordstore_loop`（`tests/integration/tst_recordstore_loop.cpp`）

## 一、被测行为摘要

`RecordStore` 负责录像片段**帧本体落盘（文件系统）**与 **SQLite 片段索引（按设备 / 通道 / 时间段检索）**，提供回放片段查询与帧加载。承接 Gateway 的片段上报、回放查询信号；本批打通索引落库、时间段检索与帧加载接口，`PlaybackSegment(0x0111)` 分段逐帧下发留回放联调批次。帧本体落文件系统 `<frameDir>/<deviceId>/<channel>/<recordId>.dat`，SQLite 只存定位路径 `filePath`，不存帧字节。

| 行为 | 被测要点 |
|---|---|
| 建库建表 | `init` 打开 / 创建 SQLite 库与 `records` 表、创建帧目录；可重复初始化与 `close` |
| 片段落盘 | `saveSegment` 帧字节写文件、索引写库；`recordId` 为主键，字段对齐 `Record` |
| 帧加载 | `loadFrames` 按 `filePath` 读回帧字节，帧数 / 顺序 / 字节与落盘一致 |
| 时间段检索 | `query` 按 `deviceId + channel + [startTs, endTs]` 相交检索，只命中时间段重叠片段 |
| 隔离 | 跨设备、跨通道检索互不混入 |
| 异常容错 | 未初始化、记录不存在、帧文件缺失、空帧列表等路径安全失败 / 返回空，不崩溃 |
| 信号承接 | 片段上报入索引；回放查询触发内部检索；本批不下发分段帧 |

## 二、用例清单

### 2.1 单元存储与检索（TC-UT-RS）

> 不启网络；库路径与帧目录用系统临时目录下唯一子目录，用例结束清理。SQLite 单写，本批不做并发。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-UT-RS-001 | init 建库建表成功 | 空临时目录 | ① `init(dbPath, frameDir)`；② `close()` | 返回 `true`；库文件与帧目录创建成功；`records` 表可写入；`close` 后资源释放 |
| TC-UT-RS-002 | 落片段写索引且字段一致 | 已 `init` | `saveSegment(record{recordId=1, deviceId=3001, channel=1, startTs=1000, endTs=2000, frameCount=3}, 3 帧)` | 返回 `true`；`query(3001,1,0,∞)` 命中该记录；`deviceId/channel/startTs/endTs/frameCount` 回读一致 |
| TC-UT-RS-003 | 帧本体落盘并按序读回 | 已 `init`，片段含 3 帧（字节互不相同） | ① `saveSegment(...)`；② `loadFrames(record)` | 帧文件位于 `<frameDir>/3001/1/1.dat`；`loadFrames` 返回 3 帧，顺序与字节与落盘一致 |
| TC-UT-RS-004 | 时间段相交检索命中 | 已落两段：A[1000,2000]、B[3000,4000]，均 3001-ch1 | `query(3001,1,1500,3500)` | 命中 A、B 两段；区间外片段不返回；返回记录的起止时间与库内一致 |
| TC-UT-RS-005 | 设备 + 通道隔离检索 | 已落 3001-ch1、3002-ch1、3001-ch2 各一段 | 分别 `query(3001,1)`、`query(3002,1)`、`query(3001,2)` | 各查询只命中对应设备 + 通道片段，不交叉混入 |
| TC-UT-RS-006 | 不相交 / 不存在检索返回空 | 已落 3001-ch1 一段 [1000,2000] | ① `query(3001,1,5000,6000)`；② `query(9999,1,0,∞)` | 两次均返回空列表，不崩溃 |
| TC-UT-RS-007 | 未初始化调用安全失败 | 未 `init`（全新对象） | 依次调 `saveSegment`、`query`、`loadFrames` | `saveSegment` 返回 `false`；`query` / `loadFrames` 返回空；进程不崩溃、无断言 |
| TC-UT-RS-008 | 帧文件缺失容错读空 | 已落片段并记录索引，随后删除其 `.dat` 文件 | `loadFrames(record)` | 返回空列表，不抛异常；索引记录仍在库中可被 `query` 查到 |

> 补充观察（不单独列失败用例）：空帧列表 `frames` 为空时允许落索引，`frameCount=0`、不生成帧文件，`loadFrames` 返回空；同 `recordId` 重复保存按主键覆盖更新，不产生第二条索引。

### 2.2 集成信号承接与回放检索（TC-INT-RS）

> 前置共性：进程内构造 `Gateway` 监听 `127.0.0.1:0`（系统分配端口），Gateway 信号接线到 RecordStore 槽；库 / 帧目录用临时唯一目录；主动连接 socket 先 `waitForConnected(3000)` 再写帧。索引状态通过 `query(...)` 观察；本批不做 `PlaybackSegment` 下行，客户端 socket 侧只验证"不出现分段帧"。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-RS-001 | 片段上报入索引 | Gateway + RecordStore 已接线 | 设备连接发 `SegmentReport(0x0011)`（Record 载荷：3001-ch1，[1000,2000]，frameCount=3）；等待信号承接 | `query(3001,1,0,∞)` 命中该记录；`deviceId/channel/startTs/endTs/frameCount` 与上报帧一致 |
| TC-INT-RS-002 | 多片段上报索引齐全 | 同上 | 设备连续上报 3 段（不同时间段，同设备同通道） | `query(3001,1,0,∞)` 返回 3 段，起止时间 / 帧数逐条对应，无重复条目 |
| TC-INT-RS-003 | 回放查询按时间段命中 | 库内已落 A[1000,2000]、B[3000,4000] | 客户端连接发 `PlaybackQuery(0x0110)`（3001-ch1，区间 [1500,3500]，seq=31）；等待 `onPlaybackQueryReceived` | 内部检索命中 A、B 两段；返回记录与时间段相交一致（本批仅观察检索结果，不组装分段帧） |
| TC-INT-RS-004 | 回放查询不相交返回空 | 库内已落一段 [1000,2000] | 客户端发 `PlaybackQuery`（区间 [5000,6000]，seq=32） | 检索结果为空列表，进程不崩溃 |
| TC-INT-RS-005 | 回放跨设备 / 通道隔离 | 库内已落 3001-ch1、3002-ch1 各一段 | 客户端分别发 `PlaybackQuery`（3001-ch1、3002-ch1） | 两次检索结果各自只含对应设备 + 通道片段，不串号 |
| TC-INT-RS-006 | 上报片段帧本体集成回读 | 已上报一段含 3 帧的片段 | 对命中记录调 `loadFrames` | 回读 3 帧，帧数 / 顺序 / 字节与落盘一致 |
| TC-INT-RS-007 | 回放请求本批不下发分段帧 | 库内已有片段 | 客户端发 `PlaybackQuery`；在客户端 socket 用 `FrameReassembler` 收包 | 客户端 socket 不出现 `PlaybackSegment(0x0111)` 下行帧；分段下发留联调批次 |
| TC-INT-RS-008 | 未知设备 / 通道回放查询为空 | 库内仅有 3001-ch1 | 客户端发 `PlaybackQuery`（9999-ch1） | 检索结果为空，不返回其他设备片段 |

## 三、覆盖边界（本批不计入测试结论）

- **分段逐帧下发**：`PlaybackSegment(0x0111)` 组帧与经 Gateway `sendToSession` 下发留回放联调批次，本批只到检索 / 加载接口。
- **实时帧旁路落盘**：`onFrameReported` 按片段边界累积帧字节的完整切分闭环、与 Reporter 上报对齐留联调批次；本批仅预留槽接缝。
- **过期片段自动清理**：不做；库内片段不做淘汰策略。
- **多线程并发读写**：库访问已加互斥保护，并发竞争自检随 `TC-THREAD` 阶段补。
- **Record 载荷字节级往返**：`serializeRecord / parseRecord` 编解码已由 `TC-PROTO-Payload` 覆盖，本批不重复字节级校验。
- **目录差分、实时 / 回放切换、时间轴拖动**：归客户端与后续联调批次。
- **三进程真实闭环**：留 `TC-E2E`，平台进程与客户端落地后补。
