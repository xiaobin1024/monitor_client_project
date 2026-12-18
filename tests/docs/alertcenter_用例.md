# AlertCenter 用例设计（TC-UT-AC / TC-INT-AC）

> 被测对象：`platform_server` 的 `AlertCenter`（`platform_server/include/platform/alertcenter.h`，命名空间 `platform`）
> 接口契约：`docs/类与接口设计.md` 2.6 `AlertCenter`；告警结构 `monitor::Alert` 与载荷编解码见 `shared` `serializeAlert / parseAlert`
> 层级前缀：`TC-UT-AC` 纯逻辑单元测试（不启网络、不弹界面）；`TC-INT-AC` 平台集成回环（进程内 Gateway + AlertCenter，mock 对端 socket）
> 执行方式：随 `ctest` 运行；单元目标 `test_tst_alertcenter`（`tests/unit/tst_alertcenter.cpp`），集成目标 `test_tst_alertcenter_loop`（`tests/integration/tst_alertcenter_loop.cpp`）

## 一、被测行为摘要

`AlertCenter` 汇聚设备上报的告警，在内存有界表中记录并做 `Pending → Acked` 状态流转；新告警与状态变更经 Gateway 广播在线客户端；设备离线时按设备清空其遗留告警。与 `DeviceRegistry`、`StreamDispatcher`、`RecordStore` 平级，均为 Gateway 下游消费者。表结构：主索引 `alarmId → Alert` + 设备反查索引 `deviceId → alarmIds`；编解码复用 shared 已有 `serializeAlert / parseAlert`，本批不新增序列化。

| 行为 | 被测要点 |
|---|---|
| 告警入库 | `addAlert` 平台自增分配 `alarmId`（覆盖设备上报 ID），置 `Pending` 入双索引 |
| 状态流转 | `confirmAlert` 由 `Pending → Acked`；不存在的 ID 为空操作 |
| 清除 | `clearAlert` 直接从表移除记录；不引入 `Cleared` 枚举态 |
| 列表检索 | `get` 查单条；`list` 全量 / 按 `deviceId` 过滤，跨设备不串 |
| 离线清空 | `removeByDevice` 按设备删除其全部告警，返回条数；其他设备告警保留 |
| 容量淘汰 | 内存表有界（上限 `kMaxAlerts = 500`），超界按入表顺序淘汰最旧 |
| 信号通知 | 入表发 `alertRaised`，状态流转 / 清除发 `alertStateChanged`（观察信号） |
| 下行协议 | 槽内遍历 `clientSessions()` 经 Gateway `sendToSession` 广播 `AlertDispatch(0x0112)`，载荷 `serializeAlert` |
| 隔离 | 告警按 `deviceId` 归属，跨设备 / 跨通道互不混入 |

## 二、用例清单

### 2.1 单元表操作（TC-UT-AC）

> 纯内存表操作，不启网络；构造时 Gateway 指针传空，表方法不触发实际下发。信号用同线程直连 lambda 记录，不依赖事件循环。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-UT-AC-001 | 入库分配自增告警 ID | 空表 | ① `addAlert(alert{deviceId=3001, type=OverLimit, level=High, message="越限"})`；② `get(id)` | 返回 `alarmId>0`；回读 `status=Pending`，`deviceId/type/level/message` 一致；入参自带的 `alarmId` 被平台分配值覆盖 |
| TC-UT-AC-002 | 多条入库 ID 自增不重复 | 空表 | 连续 `addAlert` 3 条 | 3 条 `alarmId` 互不相同、严格递增；`list(0)` 返回 3 条 |
| TC-UT-AC-003 | 待确认转已确认 | 已入库一条 Pending 告警 | ① `confirmAlert(alarmId)`；② `get(alarmId)` | 回读 `status=Acked`；记录仍在表中 |
| TC-UT-AC-004 | 确认不存在 ID 为空操作 | 空表 | `confirmAlert(99999)` | 不崩溃、不创建记录；表仍为空 |
| TC-UT-AC-005 | 清除告警直接移除 | 已入库一条 | ① `clearAlert(alarmId)`；② `get(alarmId)`；③ `list(0)` | `get` 返回默认无效值（`deviceId=0`）；`list` 不含该条；不新增清除状态枚举 |
| TC-UT-AC-006 | 清除不存在 ID 为空操作 | 空表 | `clearAlert(99999)` | 不崩溃，不创建条目 |
| TC-UT-AC-007 | 查单条不存在返回默认值 | 空表 | `get(99999)` | 返回 `monitor::Alert{}`（`deviceId=0` 的默认无效值），不抛异常 |
| TC-UT-AC-008 | 列表按设备过滤与隔离 | 已入库：3001 两条、3002 一条 | ① `list(0)`；② `list(3001)`；③ `list(3002)` | 全量 3 条；`list(3001)` 仅 2 条且设备号均为 3001；`list(3002)` 仅 1 条；跨设备不混入 |
| TC-UT-AC-009 | 离线按设备清空且保留他设备 | 已入库：3001 两条、3002 一条 | `removeByDevice(3001)` | 返回 2；`list(3001)` 为空；`list(3002)` 仍含 3002 那条 |
| TC-UT-AC-010 | 超界淘汰最旧 | 空表 | 入库 `kMaxAlerts + 1` 条同设备告警 | 表内条数为 `kMaxAlerts`；最先入库的第 1 条被淘汰，最新条目仍在 |

> 补充观察（不单独列失败用例）：入表后 `alertRaised` 触发一次，确认 / 清除后 `alertStateChanged` 触发一次；出表返回值为拷贝，修改返回副本不影响表内记录。

### 2.2 集成信号承接与告警广播（TC-INT-AC）

> 前置共性：进程内构造 `Gateway` 监听 `127.0.0.1:0`（系统分配端口），Gateway 信号接线到 AlertCenter 槽；主动连接 socket 先 `waitForConnected(3000)` 再写帧。表状态通过 `list(...)` 观察；下行帧在客户端 socket 用 `FrameReassembler` 收包解帧，载荷用 `serializeAlert / parseAlert` 往返校验。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-AC-001 | 告警上报入表并广播客户端 | 客户端 A 已连接，Gateway 接线 AlertCenter | 设备连接后发 `AlertReport(0x0012)`（3001-ch1，OverLimit/High，message="越限"） | `list(3001)` 命中该告警，字段与上报一致；A 收到一条 `AlertDispatch(0x0112)`，载荷解析出的 `deviceId/type/level/status/message` 与上报一致 |
| TC-INT-AC-002 | 多设备多告警入表按设备隔离 | 客户端在线 | 设备 3001 上报 2 条、设备 3002 上报 1 条 | `list(3001)` 2 条、`list(3002)` 1 条；各条设备号归属正确，不串号 |
| TC-INT-AC-003 | 客户端确认回流状态流转 | 表内已有一条 3001 待确认告警 | 客户端 A 发 `AlertAck(0x0113)`（`alarmId`，seq=21） | 表内该告警 `status=Acked`；A 收到状态变更 `AlertDispatch`，载荷 `status=Acked`；`seq` 回填客户端请求帧头 |
| TC-INT-AC-004 | 确认不存在告警不崩溃 | 表内无 99999 | 客户端发 `AlertAck`（alarmId=99999，seq=22） | 进程不崩溃；不产生异常下行帧；表无新增条目 |
| TC-INT-AC-005 | 设备离线清空其告警 | 表内已有 3001 两条、3002 一条 | 触发 `deviceOffline(3001, reason)` | `list(3001)` 为空；`list(3002)` 仍含 3002 那条；离线清空本批不主动下发清除帧 |
| TC-INT-AC-006 | 离线重连后空表重新累积 | 3001 已离线清空 | 3001 重连注册后再上报一条新告警 | 新告警正常入表；断线前遗留告警不带回，表内仅新会话条目 |
| TC-INT-AC-007 | 新告警广播全部在线客户端 | 客户端 A、B 均在线 | 设备上报一条告警 | A、B 各自收到一条 `AlertDispatch`，载荷一致；不出现只推单客户端的定向行为 |
| TC-INT-AC-008 | 告警载荷字段往返一致 | 客户端在线 | 设备上报一条含完整字段的告警（channel/type/level/timestamp/message） | 客户端收到的 `AlertDispatch` 载荷经 `parseAlert` 还原后，各字段与上报逐条一致，无缺字段 / 越界 |

## 三、覆盖边界（本批不计入测试结论）

- **离线清除通知下行**：设备离线摘除告警时本批只清表，不主动向客户端下发"清除"帧；清除通知是否随目录差分 / 告警列表全量下发，留装配与客户端联调阶段定。
- **告警 ACK 回设备**：本批只做平台内状态流转与对客户端广播；是否再向采集端回 `CmdAck` 配对重发归后续闭环批次。
- **告警持久化 / 过期清理**：内存有界表，不落磁盘；不做过期定时器清理，超界只淘汰最旧。
- **多线程并发读写**：表访问已加互斥锁，并发竞争自检随 `TC-THREAD` 阶段补。
- **Alert 载荷字节级往返**：`serializeAlert / parseAlert` 编解码已由 `TC-PROTO-Payload` 覆盖，本批只做业务字段一致性校验，不重复字节级校验。
- **告警列表分页 / 时间范围过滤 / 点击定位画面**：归客户端 `AlertPanel` 与后续联调批次。
- **三进程真实闭环**：留 `TC-E2E`，平台进程与客户端落地后补。
