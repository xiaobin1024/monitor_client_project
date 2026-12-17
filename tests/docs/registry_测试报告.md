# DeviceRegistry 测试报告（TC-UT-DR / TC-INT-DR）

> 被测对象：`platform_server` 的 `DeviceRegistry`（`platform_server/include/platform/registry.h`，命名空间 `platform`）
> 对应用例设计：`tests/docs/registry_用例.md`
> 测试代码：`tests/unit/tst_device_registry.cpp`、`tests/integration/tst_registry.cpp`
> 报告日期：2026-12-17

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Core / Network / Test） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 对端隔离 | 单元用例纯内存表操作，不启网络；集成用例进程内 `Gateway` 内置 `QTcpServer`，监听 `127.0.0.1:0`（系统分配端口），`QTcpSocket` 主动连接模拟采集端 / 客户端，本地回环通信，不连真实对端、不弹界面 |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 单元 `test_tst_device_registry` | 8 个 gtest 用例 | 8 | 0 | 100% |
| 集成 `test_tst_registry` | 10 个 gtest 用例 | 10 | 0 | 100% |
| 全量 CTest 回归 | 15 个测试目标 | 15 | 0 | 100% |

单目标稳定性：`test_tst_registry` 连跑 3 次，每次 10/10 通过，无偶发失败。

全量回归明细（CTest）：

```
 1/15  unit/tst_crc16 ................... Passed    0.03 sec
 2/15  unit/tst_codec ................... Passed    0.14 sec
 3/15  unit/tst_sequence ................ Passed    0.14 sec
 4/15  protocol/tst_frame_codec ......... Passed    0.14 sec
 5/15  protocol/tst_command_code ........ Passed    0.03 sec
 6/15  protocol/tst_payload_codec ...... Passed    0.03 sec
 7/15  unit/tst_virtual_source .......... Passed    0.10 sec
 8/15  unit/tst_device_manager .......... Passed    0.05 sec
 9/15  unit/tst_frame_source_factory ..... Passed    0.10 sec
10/15  integration/tst_reporter .......... Passed    8.88 sec
11/15  integration/tst_session .......... Passed    1.18 sec
12/15  integration/tst_gateway ............ Passed    7.32 sec
13/15  integration/tst_device_session ..... Passed    0.57 sec
14/15  unit/tst_device_registry .......... Passed    0.05 sec
15/15  integration/tst_registry .......... Passed    0.92 sec
100% tests passed, 0 tests failed out of 15
Total Test time (real) = 19.75 sec
```

## 三、逐条用例结果

### 3.1 单元表操作（TC-UT-DR）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-UT-DR-001 | `AddAndQuery` | 通过 | `upsert` 设备 3001（fps=15）后 `exists(3001)==true`，`list().size()==1`，`get` 回读 deviceId / fps / 名称与录入一致 |
| TC-UT-DR-002 | `UpsertSameIdOverwrites` | 通过 | 同号 3001 先录旧条目（fps=10，"旧设备"）再 upsert 新条目（fps=15，"新设备"）；目录仍为 1 条，回读为新字段，无重复条目 |
| TC-UT-DR-003 | `RemoveSpecified` | 通过 | 录入 3001 / 3002 后 `remove(3001)`；目录剩 1 条，`exists(3001)==false`，3002 仍在且字段不变 |
| TC-UT-DR-004 | `RemoveMissingIsNoop` | 通过 | 空表 `remove(999)` 不崩溃，目录仍为空，不创建条目 |
| TC-UT-DR-005 | `GetMissingReturnsDefault` | 通过 | 空表 `get(999)` 返回默认 `Device`，`deviceId==0`；`exists(999)==false` |
| TC-UT-DR-006 | `ListIsCopy` | 通过 | `list()` 返回副本两条；改动副本条目的 fps 不影响内部目录，回读内部表 fps 仍为 15、条数仍为 2 |
| TC-UT-DR-007 | `MarkOnlineAndNoop` | 通过 | 目录内 3001 标记离线后回读 `status==Offline`，再标记在线回读 `Online`；对不存在设备 999 标记为空操作，不新增条目 |
| TC-UT-DR-008 | `EmptyList` | 通过 | 空表 `list()` 返回空 `QVector`，`size()==0` |

### 3.2 集成信号承接与目录应答（TC-INT-DR）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-DR-001 | `DeviceRegisteredUpserted` | 通过 | 设备连接发 `DeviceRegister`（3001，fps=15）；`exists(3001)==true`，回读 deviceId / fps / 名称与注册帧一致 |
| TC-INT-DR-002 | `MultiDeviceRegisteredConsistent` | 通过 | 3 条设备连接分别注册 3001 / 3002 / 3003（fps 15 / 12 / 10）；目录 3 条，逐台 fps 一致，无重复条目 |
| TC-INT-DR-003 | `HeartbeatRefreshesEntry` | 通过 | 3001 注册后发心跳（fps=12、时间戳 1734153600123）；回读 fps 与心跳时间戳已刷新，条目仍在目录中 |
| TC-INT-DR-004 | `UnknownHeartbeatDropped` | 通过 | 空目录直接发 3001 心跳；目录不新增 3001，`list()` 为空，进程不崩溃（未知心跳丢弃记日志，不补登） |
| TC-INT-DR-005 | `OfflineRemovesEntry` | 通过 | 3001 注册后关闭连接，承接 `deviceOffline` 摘除；目录不含 3001，`exists(3001)==false`，不保留置灰条目 |
| TC-INT-DR-006 | `ListQueryAnsweredToClient` | 通过 | 目录含 2 台设备，客户端发目录查询（seq=21）；收到 `DeviceListResp`，设备数量 2，帧头 `seq==21` 回填 |
| TC-INT-DR-007 | `EmptyListQueryAnsweredZero` | 通过 | 空目录客户端发查询（seq=22）；收到 `DeviceListResp`，解析设备数量 0，`seq==22` |
| TC-INT-DR-008 | `MultiClientConcurrentQueriesNoCross` | 通过 | 目录含 2 台设备，2 条客户端连接各发查询（seq=23 / 24）；两侧各收应答，seq 分别回填正确，列表均为 2 台，不串号 |
| TC-INT-DR-009 | `ReconnectSameIdNoDuplicate` | 通过 | 3001 注册后关闭（摘除），同号重连重新注册；目录中 3001 仅 1 条，fps 为新值 12，无残留旧条目 |
| TC-INT-DR-010 | `AnswerOnlyToQueryClient` | 通过 | 1 台设备在线 + 1 条客户端连接；查询应答只出现在客户端 socket，设备连接 socket 无 `DeviceListResp` 帧 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 信号→槽参数位置错位，编译失败 | 信号 `deviceRegistered(Session*, const Device&)` 直连槽 `onRegistered(const Device&)`，`makeCallableObject` 专用化失败、`connectImpl` 报 7 参数不匹配 | Qt 信号槽按位置从左对齐，槽只能忽略信号**尾部**多余参数，不能跳过头部的 `Session*`；信号首参与槽首参类型不符 | 接线改为 lambda 适配：`deviceRegistered` lambda 丢弃 `Session*` 后调 `onRegistered(d)`；`deviceHeartbeat` lambda 取 `(id, d)` 调 `onHeartbeat`；`deviceOffline` lambda 取 `id` 调 `onOffline`；`deviceListQueryReceived` 原样转发 `(session, seq)` |
| `Device.name` 类型误用 `QString` | 编译期 `d.name = QString::fromUtf8(...)` 与 `EXPECT_EQ(..., QString)` 类型不匹配 | `Device` 为纯标准库结构，`name` 是 `std::string`，不依赖 Qt | 用例侧统一改 `std::string` 赋值与 `std::string("...")` 比较 |
| 注册帧发送括号多闭 | 个别 `send(...)` 行末尾多一个 `)`，`C2059: 语法错误:“)”` | 手写组帧发送时括号计数冗余 | 逐条核对 `send / serializeDevice / makeDevice` 三层括号，修正为三个闭括号 |
| 连接建立竞态（沿用 Session / Gateway 批次经验） | 主动连接方 `connectToHost` 后立即 `write`，字节可能排在握手前队列，对端收不到 | 两侧连接事件异步派发，先后顺序不保证 | 桩 `connectClient()` 先 `waitForConnected(3000)`，确认真正连上后再返回写入 |

## 五、覆盖边界（本批不计入测试结论）

- **多线程并发读写**：目录表已加互斥锁，并发竞争自检随 `TC-THREAD` 阶段补；本批为单线程事件循环回环。
- **目录差分增量推送、客户端在线状态展示与刷新**：归客户端 `DeviceList` 与后续批次，本批只做全量目录应答。
- **目录持久化**：不做，目录为内存态，进程重启后重新注册入表。
- **心跳超时踢线判定**：由 Gateway 扫描完成，Registry 只接 `deviceOffline` 信号摘除条目。
- **目录列表载荷字节级往返**：已由 `TC-PROTO-PC-011~013`（多设备往返 / 空列表 / 列表截断安全失败）覆盖，本批不重复编解码字节校验。
- **订阅转发、告警流转、录像检索、配置配对**：归 `StreamDispatcher / AlertCenter / RecordStore / ConfigCenter`，本批不接。
- **三进程真实闭环**：留 `TC-E2E`，平台进程与客户端落地后补。

## 六、结论

`DeviceRegistry` 本批约定的目录表增 / 删 / 查 / 全量拷贝 / 存在性 / 在线状态标记、注册入表置在线、心跳刷新帧率与时间戳、未知心跳丢弃不补登、离线即摘除不保留置灰、目录查询全量应答与 seq 回填、多客户端并发查询不串号、断线重连去重、应答只回查询客户端，全部验证通过；既有 shared / 帧源 / 协议 / DeviceManager / Reporter / Session / Gateway / DeviceSession 用例无回归。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
