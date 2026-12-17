# DeviceRegistry 用例设计（TC-UT-DR / TC-INT-DR）

> 被测对象：`platform_server` 的 `DeviceRegistry`（`platform_server/include/platform/registry.h`，命名空间 `platform`）
> 接口契约：`docs/类与接口设计.md` 2.3 `DeviceRegistry`；目录列表载荷编解码见 `shared` `serializeDeviceList / parseDeviceList`
> 层级前缀：`TC-UT-DR` 纯逻辑单元测试（不启网络、不弹界面）；`TC-INT-DR` 平台集成回环（进程内 Gateway + Registry，mock 对端 socket）
> 执行方式：随 `ctest` 运行；单元目标 `test_tst_device_registry`（`tests/unit/tst_device_registry.cpp`），集成目标 `test_tst_registry`（`tests/integration/tst_registry.cpp`）

## 一、被测行为摘要

`DeviceRegistry` 维护平台侧**在线设备目录**（`QHash<quint32, Device>`，互斥锁保护），承接 Gateway 分发的注册 / 心跳 / 离线信号落表与状态流转，并响应客户端目录查询、组 `DeviceListResp` 应答经 Gateway 会话下发。目录中只保留在线设备：离线即摘除；心跳到了但目录无该设备则丢弃记日志，不补登。本类不做帧转发、告警流转、录像落盘与配置下发。

| 行为 | 被测要点 |
|---|---|
| 表操作 | 新增 / 覆盖更新、移除、单条查询、全量目录、存在性、在线状态标记 |
| 去重与置换 | `deviceId` 为主键；同号重复注册 / 重连覆盖旧条目，不产生第二条 |
| 注册承接 | 设备注册帧到达 → 入表，置在线，记 `lastHeartbeat` |
| 心跳承接 | 心跳到达 → 刷新帧率 / 心跳时间戳；目录不存在则丢弃不补登 |
| 离线承接 | 设备离线信号到达 → 从目录摘除，不保留置灰条目 |
| 目录应答 | 客户端查询 → 取全量目录组 `DeviceListResp`，回填请求 `seq`，只回查询客户端 |
| 并发隔离 | 多设备 / 多客户端并发接入与查询，目录与应答互不串号 |

## 二、用例清单

### 2.1 单元表操作（TC-UT-DR）

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-UT-DR-001 | 新增设备可查询 | 空目录 | ① `upsert` 一条设备（deviceId=3001，fps=15）；② `exists`、`get`、`list` 读取 | `exists(3001)==true`；`list().size()==1`；`get(3001)` 回读字段与录入一致 |
| TC-UT-DR-002 | 同号重复 upsert 覆盖不追加 | 已录入 A（3001，fps=10，名"旧设备"） | 再 `upsert` 同号 B（fps=15，名"新设备"） | `list().size()` 仍为 1；回读内容为 B 的新字段，不出现重复条目 |
| TC-UT-DR-003 | 移除指定设备 | 已录入两条（3001、3002） | `remove(3001)` | `list().size()==1`；`exists(3001)==false`；3002 仍在且字段不变 |
| TC-UT-DR-004 | 移除不存在设备为空操作 | 空表 | `remove(999)` | 不崩溃，目录仍为空，无条目被创建 |
| TC-UT-DR-005 | 查不存在设备返回无效默认值 | 空表 | 调 `get(999)` | 返回默认 `Device`，`deviceId==0`；`exists(999)==false` |
| TC-UT-DR-006 | 全量目录为拷贝且顺序一致 | 已录入两条（3001、3002） | ① 取 `list()`；② 校验条目数；③ 改动返回副本中的条目 | 表内两条均在；改动返回副本不影响内部目录 |
| TC-UT-DR-007 | 在线状态标记与空操作 | 已录入一条 | ① `markOnline(3001, false)` 后 `get` 回读状态；② 对不存在设备 `markOnline(999, true)` | 目录内条目状态被标记；不存在设备为空操作，不新增条目 |
| TC-UT-DR-008 | 空目录返回空列表 | 空表 | 调 `list()` | 返回空 `QVector<Device>`，`size()==0` |

### 2.2 集成信号承接与目录应答（TC-INT-DR）

> 前置共性：进程内构造 `Gateway` 监听 `127.0.0.1:0`（系统分配端口），Gateway 信号接线到 Registry 槽；主动连接 socket 先 `waitForConnected(3000)` 再写帧，避免握手前队列竞态。Registry 表状态通过 `list() / exists() / get()` 观察；下行应答在客户端侧 socket 用 `FrameReassembler` 收包解帧。

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-DR-001 | 设备注册入表 | Gateway + Registry 已接线 | 设备连接发 `DeviceRegister`（deviceId=3001，Device 载荷）；等待入表 | `exists(3001)==true`；`list()` 含该设备，deviceId / name / fps 与注册帧一致 |
| TC-INT-DR-002 | 多设备并发注册目录一致 | 同上 | 起 3 条设备连接，分别注册（3001/3002/3003）；等待信号齐备 | `list().size()==3`；逐台 deviceId / name / fps 一致，无重复条目 |
| TC-INT-DR-003 | 心跳刷新条目信息 | 设备 3001 已注册 | 发 `Heartbeat`（fps=12、新 `lastHeartbeat`）；等待心跳承接 | `get(3001)` 回读 fps 与心跳时间戳已刷新；条目仍在目录中 |
| TC-INT-DR-004 | 未知设备心跳丢弃不补登 | 空目录 | 不注册直接发 `Heartbeat`（deviceId=3001）；等待窗口 | 目录不新增 3001，`exists(3001)==false`；进程不崩溃 |
| TC-INT-DR-005 | 设备离线即摘除 | 设备 3001 已注册 | 关闭该设备连接；等待 `deviceOffline` 承接 | `list()` 不含 3001，`exists(3001)==false`；目录不保留置灰条目 |
| TC-INT-DR-006 | 目录查询应答单客户端 | 目录已含 2 台设备 | 客户端连接发 `DeviceListQuery`（seq=21）；等待应答 | 客户端收到 `DeviceListResp`；列表数量 / 逐台字段与 Registry 一致；应答帧头 `seq==21` 回填 |
| TC-INT-DR-007 | 空目录查询应答数量 0 | 空目录 | 客户端发 `DeviceListQuery`（seq=22）；等待应答 | 客户端收到 `DeviceListResp`，解析出设备数量为 0；`seq==22` |
| TC-INT-DR-008 | 多客户端并发查询各收应答 | 目录已含 2 台设备 | 2 条客户端连接各发查询（seq=23、24）；等待两侧应答 | 两侧均收到 `DeviceListResp`；列表一致；各自应答 seq 回填正确，不串号 |
| TC-INT-DR-009 | 同号断线重连不产生重复 | 设备 3001 已注册 | ① 断开设备连接（摘除）；② 同号 3001 重连重新注册；等待入表 | `list()` 中 3001 仅 1 条，`exists` 计数为一，无残留旧条目 |
| TC-INT-DR-010 | 目录应答只回查询客户端 | 1 台设备在线 + 1 条客户端连接 | 客户端发 `DeviceListQuery`；分别核对设备连接与客户端连接的 socket 帧 | `DeviceListResp` 只出现在查询客户端 socket；设备连接 socket 无目录应答帧 |

## 三、覆盖边界（本批不计入测试结论）

- 多线程并发读写：目录表已加互斥锁，并发竞争自检随 `TC-THREAD` 阶段补；
- 目录差分增量推送、客户端在线状态展示与刷新：归客户端 `DeviceList` 与后续批次，本批只做全量目录应答；
- 目录磁盘持久化：不做，目录为内存态；
- 心跳超时踢线判定：由 Gateway 扫描完成，Registry 只接 `deviceOffline` 信号摘除条目；
- 目录列表载荷字节级往返：已由 `TC-PROTO-PC-011~013` 覆盖，本批不重复编解码字节校验；
- 订阅转发、告警流转、录像检索、配置配对：归 `StreamDispatcher / AlertCenter / RecordStore / ConfigCenter`，本批不接。
