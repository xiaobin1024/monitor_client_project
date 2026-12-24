# ConfigCenter 用例设计（TC-UT-CC / TC-INT-CC）

> 被测对象：`platform_server` 的 `ConfigCenter`（`platform_server/include/platform/configcenter.h`，命名空间 `platform`）
> 接口契约：`docs/类与接口设计.md` 2.7 `ConfigCenter`；配置结构 `monitor::Config` 与载荷编解码见 `shared` `serializeConfig / parseConfig`，ACK 载荷 `serializeAck / parseAck`
> 层级前缀：`TC-UT-CC` 纯逻辑单元测试（不启网络、不弹界面）；`TC-INT-CC` 平台集成回环（进程内 Gateway + ConfigCenter，mock 对端 socket）
> 执行方式：随 `ctest` 运行；单元目标 `test_tst_configcenter`（`tests/unit/tst_configcenter.cpp`），集成目标 `test_tst_configcenter_loop`（`tests/integration/tst_configcenter_loop.cpp`）

## 一、被测行为摘要

`ConfigCenter` 承接客户端配置申请，向采集端下发 `CmdPush(0x0121)`，按 `seq` 维护"请求—应答"配对表；设备 `CmdAck(0x0020)` 回写配对结果，超时未 ACK 按上限重发，到上限判定失败。与 `DeviceRegistry`、`StreamDispatcher`、`RecordStore`、`AlertCenter` 平级，均为 Gateway 下游消费者。

| 行为 | 被测要点 |
|---|---|
| 申请登记 | `applyConfig` 由平台序号器分配 `seq`，登记配对条目（含 deviceId / Config / 已重发次数 / 下次超时时间） |
| 下行下发 | 经 Gateway `sendToDevice` 发 `CmdPush`，载荷 `serializeConfig`；设备不在线 / 下发失败不进重发队列，直接上报失败 |
| ACK 配对 | `onAck(seq, resultCode)` 按 `seq` 出队；`Ok` 记成功，其他记失败；不存在 seq 为空操作 |
| 超时重发 | 单 QTimer 周期扫描；到超时点且未超上限则重发、累加次数、刷新超时时间；不每条挂独立定时器 |
| 超限判定 | 重发次数达上限仍未 ACK，出队并发 `configTimeout` + `configApplied(false)` |
| 离线摘除 | 设备离线摘除其全部待配对条目，不补发离线期间配置 |
| 结果回传 | 成功 / 失败 / 超限 / 离线摘除四个分支，都经 Gateway 向来源客户端会话回 `ConfigAck(0x0122)`，`seq` 回填客户端请求序号，载荷复用 `serializeAck(resultCode, message)`；来源会话已断开则静默丢弃 |
| 观察信号 | `configApplied(deviceId, ok)` 最终结果；`configTimeout(deviceId, config)` 超限观察通知 |

## 二、用例清单

### 2.1 单元配对表与重发判定（TC-UT-CC）

> 纯内存配对表操作，不启网络；构造时 Gateway 指针传空，下发动作跳过。超时推进通过内部扫描入口 `tickRetry()` 直接驱动，不依赖真实时钟等待。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-UT-CC-001 | 申请登记配对条目 | 空表 | `applyConfig(nullptr, 0, 3001, cfg)` | 返回 `seq>0`；`pendingCount(0)=1`；条目内 deviceId / Config / retries=0 与入参一致 |
| TC-UT-CC-002 | 序号自增不重复 | 空表 | 连续 `applyConfig` 3 条 | 3 个 `seq` 互不相同、严格递增；`pendingCount=3` |
| TC-UT-CC-003 | ACK 成功出队 | 表内一条待配对 | `onAck(seq, Ok)` | 条目出队，`pendingCount=0`；触发 `configApplied(3001, true)` |
| TC-UT-CC-004 | ACK 失败码出队 | 表内一条待配对 | `onAck(seq, NoDevice)` | 条目出队；触发 `configApplied(3001, false)` |
| TC-UT-CC-005 | ACK 不存在 seq 空操作 | 空表 | `onAck(99999, Ok)` | 不崩溃、不创建条目；`pendingCount=0` |
| TC-UT-CC-006 | 离线摘除本设备条目 | 3001 两条、3002 一条 | `onDeviceOffline(3001, 2)` | 3001 条目全部移除；3002 条目保留；`pendingCount(3001)=0` |
| TC-UT-CC-007 | 未到超时不重发 | 条目 `nextRetryTs` 在未来 | `tickRetry()` | 条目保留，retries 不变，不触发下发 |
| TC-UT-CC-008 | 到点未超上限重发一次 | 条目已到超时、retries < max | `tickRetry()` | 条目仍在，retries +1，刷新下次超时时间；下发动作经 Gateway（空指针跳过） |
| TC-UT-CC-009 | 超上限判定失败 | 条目 retries 已达 maxRetries | `tickRetry()` | 条目出队；触发 `configTimeout(3001, cfg)` 与 `configApplied(3001, false)` |
| TC-UT-CC-010 | 重发间隔 / 上限可配置 | 空表 | `setTimeout(ms)` / `setMaxRetries(n)` 后申请并推进 | 内部记录的间隔与上限取配置值，缺省回落到 `CMD_RETRY_INTERVAL_MS` / `CMD_RETRY_MAX` |

> 补充观察：出队返回值 / 条目为拷贝，外部修改不影响表内记录；ACK 成功与失败都不再保留待配对条目。

### 2.2 集成信号承接与下发回环（TC-INT-CC）

> 前置共性：进程内构造 `Gateway` 监听 `127.0.0.1:0`（系统分配端口），Gateway 信号接线到 ConfigCenter 槽；主动连接 socket 先 `waitForConnected(3000)` 再写帧。配对状态通过 `pendingCount(...)` 观察；下行帧在设备 socket 用 `FrameReassembler` 收包解帧，载荷用 `serializeConfig / parseConfig`；发回客户端的 `ConfigAck` 用 `parseAck` 校验结果码与回填 `seq`。测试侧缩短重发间隔与上限以加快回环。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-CC-001 | 申请下发并 ACK 成功 | 设备已注册在线，客户端在线 | 客户端发 `ConfigApply(0x0120)`（3001 配置）；设备回 `CmdAck(0x0020, Ok)` | 设备会话收到一条 `CmdPush(0x0121)`，载荷 `parseConfig` 字段一致；最终 `configApplied(3001, true)`；待配对清空；客户端收到一条 `ConfigAck(0x0122)`，`resultCode=Ok`，`seq` 回填客户端请求序号 |
| TC-INT-CC-002 | ACK 失败码上报失败 | 设备在线，待配对一条 | 设备回 `CmdAck(NoDevice)` | `configApplied(3001, false)`；条目出队；客户端收到 `ConfigAck(NoDevice)`，`seq` 回填请求序号 |
| TC-INT-CC-003 | 设备不在线申请不进队列 | 无 3009 设备会话 | 客户端申请配置到 3009 | 不下发 `CmdPush`；不进重发队列，`pendingCount(3009)=0`；`configApplied(3009, false)`；客户端收到 `ConfigAck(NoDevice)` |
| TC-INT-CC-004 | 超时未 ACK 重发后超限 | 设备在线但不回 ACK，缩短间隔 / 上限 | 申请后等待扫描到点 | 到点重发 `CmdPush`，重发次数符合配置；达上限后 `configApplied(false)` + `configTimeout` 触发；客户端收到 `ConfigAck(BusyTimeout)` |
| TC-INT-CC-005 | 多设备配对隔离 | 3001、3002 均在线 | 分别申请配置；只回 3001 的 ACK | 3001 记成功、3002 仍待配对；ACK 互不串号；仅 3001 来源客户端收到 `ConfigAck(Ok)` |
| TC-INT-CC-006 | 离线摘除待配对条目 | 3001 有待配对条目，3002 无 | 断开 3001 设备 | 3001 待配对条目移除，后续扫描不再向其重发；3002 不受影响；3001 来源客户端收到 `ConfigAck(NoDevice)` |
| TC-INT-CC-007 | CmdPush 载荷字段往返一致 | 设备在线 | 申请一条含完整字段的配置（channel/fps/threshold/enabled/name） | 设备收到的 `CmdPush` 载荷经 `parseConfig` 还原，各字段与申请逐条一致，无缺字段 / 越界 |
| TC-INT-CC-008 | 重复 ACK 同 seq 为空操作 | 条目已被首次 ACK 出队 | 再回一次同 seq 的 `CmdAck` | 第二次不崩溃、不产生新条目、不重复触发结果信号；客户端 `ConfigAck` 仅一条、不重复回传 |

## 三、覆盖边界（本批不计入测试结论）

- **配置项合法性校验**：阈值 / 帧率 / 通道范围校验、配置版本号与增量更新归后续联调批次。
- **配置持久化**：配对表内存态，不落磁盘；平台重启后待配对条目清空。
- **多线程并发读写**：配对表已加互斥锁，并发竞争自检随 `TC-THREAD` 阶段补；本批为单线程事件循环回环。
- **Config / ACK 载荷字节级往返**：`serializeConfig / parseConfig`、`serializeAck / parseAck` 已由 `TC-PROTO-Payload` 覆盖，本批只做业务字段一致性校验。
- **cmdType 指令类型枚举**：Reporter 侧暂占位 0，指令类型细化归后续批次。
- **三进程真实闭环**：留 `TC-E2E`，平台进程与客户端落地后补。
