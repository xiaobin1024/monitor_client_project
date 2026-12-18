# RecordStore 测试报告（TC-UT-RS / TC-INT-RS）

> 被测对象：`platform_server` 的 `RecordStore`（`platform_server/include/platform/recordstore.h`，命名空间 `platform`）
> 对应用例设计：`tests/docs/recordstore_用例.md`
> 测试代码：`tests/unit/tst_recordstore.cpp`、`tests/integration/tst_recordstore_loop.cpp`
> 报告日期：2026-12-18

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Core / Network / Sql / Test） |
| 存储 | SQLite（Qt6 Sql 驱动 `QSQLITE`，插件 `sqldrivers/qsqlite.dll` 随测试 exe 部署） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 对端隔离 | 单元用例不启网络，`QTemporaryDir` 隔离库文件与帧目录；集成用例进程内 `Gateway` 内置 `QTcpServer`，监听 `127.0.0.1:0`（系统分配端口），`QTcpSocket` 主动连接模拟采集端 / 客户端，本地回环通信，不连真实对端、不弹界面 |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 单元 `test_tst_recordstore` | 10 个 gtest 用例（8 主用例 + 2 补充观察） | 10 | 0 | 100% |
| 集成 `test_tst_recordstore_loop` | 8 个 gtest 用例 | 8 | 0 | 100% |
| 全量 CTest 回归 | 19 个测试目标 | 19 | 0 | 100% |

单目标稳定性：`test_tst_recordstore_loop` 连跑 3 次，每次 8/8 通过，退出码 0，无偶发失败。

全量回归明细（CTest）：

```
 1/19  unit/tst_crc16 ................... Passed    0.03 sec
 2/19  unit/tst_codec ................... Passed    0.14 sec
 3/19  unit/tst_sequence ................ Passed    0.14 sec
 4/19  protocol/tst_frame_codec ......... Passed    0.14 sec
 5/19  protocol/tst_command_code ........ Passed    0.03 sec
 6/19  protocol/tst_payload_codec ....... Passed    0.03 sec
 7/19  unit/tst_virtual_source .......... Passed    0.10 sec
 8/19  unit/tst_device_manager .......... Passed    0.05 sec
 9/19  unit/tst_frame_source_factory .... Passed    0.12 sec
10/19  integration/tst_reporter .......... Passed    9.00 sec
11/19  integration/tst_session .......... Passed    1.17 sec
12/19  integration/tst_gateway ........... Passed    7.40 sec
13/19  integration/tst_device_session .... Passed    0.56 sec
14/19  unit/tst_device_registry .......... Passed    0.16 sec
15/19  integration/tst_registry .......... Passed    0.95 sec
16/19  unit/tst_dispatcher ............... Passed    0.17 sec
17/19  integration/tst_dispatcher_loop .. Passed    2.26 sec
18/19  unit/tst_recordstore .............. Passed    0.35 sec
19/19  integration/tst_recordstore_loop .. Passed    0.73 sec
100% tests passed, 0 tests failed out of 19
Total Test time (real) = 23.54 sec
```

## 三、逐条用例结果

### 3.1 单元存储与检索（TC-UT-RS）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-UT-RS-001 | `InitCreatesDbAndDir` | 通过 | `init` 返回 `true`；库文件与帧目录创建成功；`close` 后再检索不崩溃 |
| TC-UT-RS-002 | `SaveSegmentWritesIndex` | 通过 | 落 3 帧片段后 `query(3001,1,0,0)` 命中 1 条，recordId / deviceId / channel / startTs / endTs / frameCount 回读一致 |
| TC-UT-RS-003 | `FramesPersistedAndReadBackInOrder` | 通过 | 帧文件落在 `frameDir/3001/1/1.dat`；`loadFrames` 读回 3 帧，顺序与字节与落盘一致 |
| TC-UT-RS-004 | `QueryByTimeRangeOverlap` | 通过 | 落 A[1000,2000]、B[3000,4000]，查询区间 [1500,3500] 命中两段，recordId 对应正确 |
| TC-UT-RS-005 | `QueryIsolatedByDeviceAndChannel` | 通过 | 落 3001-ch1、3002-ch1、3001-ch2 各一段；分别检索各命中 1 条，不交叉混入 |
| TC-UT-RS-006 | `QueryNoOverlapOrMissingReturnsEmpty` | 通过 | 不相交区间 [5000,6000] 与不存在设备 9999 检索均返回空列表 |
| TC-UT-RS-007 | `UninitializedSafeFail` | 通过 | 未 `init` 时 `saveSegment` 返回 `false`，`query` / `loadFrames` 返回空，进程不崩溃 |
| TC-UT-RS-008 | `MissingFrameFileTolerated` | 通过 | 删除片段 `.dat` 文件后 `loadFrames` 返回空；索引记录仍在库中可被 `query` 查到 |
| 补充观察 | `EmptyFramesAllowed` | 通过 | 空帧列表允许落索引，`frameCount=0`，不生成帧文件，`loadFrames` 返回空 |
| 补充观察 | `SameRecordIdOverwrites` | 通过 | 同 `recordId` 重复保存按主键覆盖，目录仍 1 条，起止时间与帧数为新值，无重复条目 |

### 3.2 集成信号承接与回放检索（TC-INT-RS）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-RS-001 | `SegmentReportedIndexed` | 通过 | 设备发 `SegmentReport`（Record 载荷）；`query(3001,1,0,0)` 命中，deviceId / channel / 起止时间 / frameCount 与上报帧一致 |
| TC-INT-RS-002 | `MultiSegmentIndexed` | 通过 | 连续上报 3 段；`query(3001,1,0,0)` 返回 3 条，无重复条目 |
| TC-INT-RS-003 | `PlaybackQueryTriggersRetrieval` | 通过 | 库内落两段后客户端发 `PlaybackQuery`；回放槽被触发，内部检索命中已落片段 |
| TC-INT-RS-004 | `PlaybackQueryEmptyStore` | 通过 | 空库发 `PlaybackQuery`；槽被触发不崩溃，检索结果为空 |
| TC-INT-RS-005 | `QueryIsolatedAcrossDeviceChannel` | 通过 | 上报 3001-ch1、3002-ch1 各一段；两次检索各命中 1 条，不串设备 / 通道 |
| TC-INT-RS-006 | `FramesReadBackThroughStore` | 通过 | 落 3 帧片段后 `loadFrames` 读回 3 帧，顺序与字节一致 |
| TC-INT-RS-007 | `NoSegmentDispatchOnPlaybackQuery` | 通过 | 客户端发 `PlaybackQuery` 后，socket 侧不出现 `PlaybackSegment(0x0111)` 分段帧（分段下发留联调批次） |
| TC-INT-RS-008 | `QueryUnknownDeviceEmpty` | 通过 | 库内仅有 3001-ch1，查询 9999-ch1 返回空 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 单元测试 `init` 返回 `false`，9 条用例失败 | 单元进程内 `QSqlDatabase::open()` 失败，集成回环却正常 | 单元测试仅链 `gtest_main`、无 `QCoreApplication` 实例，Qt Sql 动态驱动插件无法经插件框架加载，导致 `QSQLITE` 驱动不可用 | 单元测试自带 `main`，先构造 `QCoreApplication` 再 `InitGoogleTest`；CMake 去掉 `GTest::gtest_main` 避免 main 冲突；集成用例本就有 `QCoreApplication`，不受影响 |
| Sql 驱动插件部署 | CTest 子进程不继承 IDE / shell 的 PATH，需独立定位 `qsqlite.dll` | Qt 按 exe 目录下 `sqldrivers/` 查找 Sql 驱动插件 | 两个 RecordStore 测试目标 POST_BUILD 创建 `sqldrivers` 目录并拷贝 `qsqlite.dll`，与离屏平台 / JPEG 插件部署方式一致 |

## 五、覆盖边界（本批不计入测试结论）

- **分段逐帧下发**：`PlaybackSegment(0x0111)` 组帧与经 Gateway `sendToSession` 下发留回放联调批次，本批只到检索 / 加载接口。
- **实时帧旁路落盘**：`onFrameReported` 按片段边界累积帧字节的完整切分闭环、与 Reporter 上报对齐留联调批次，本批仅预留槽接缝。
- **过期片段自动清理**：不做；库内片段不做淘汰策略。
- **多线程并发读写**：库访问已加互斥锁，并发竞争自检随 `TC-THREAD` 阶段补；本批为单线程事件循环回环。
- **Record 载荷字节级往返**：`serializeRecord / parseRecord` 编解码已由 `TC-PROTO-Payload` 覆盖，本批不重复字节级校验。
- **目录差分、实时 / 回放切换、时间轴拖动**：归客户端与后续联调批次。
- **三进程真实闭环**：留 `TC-E2E`，平台进程与客户端落地后补。

## 六、结论

`RecordStore` 本批约定的建库建表、片段帧本体落盘与按序读回、SQLite 索引写入与主键覆盖、设备 + 通道 + 时间段相交检索、跨设备 / 通道隔离、未初始化与帧文件缺失容错、片段上报入索引、回放查询触发内部检索、回放请求不下发分段帧、未知设备检索为空，全部验证通过；既有 shared / 帧源 / 协议 / DeviceManager / Reporter / Session / Gateway / DeviceSession / Registry / Dispatcher 用例无回归。
