# 录像落盘与回放闭环测试报告（W5：TC-PROTO-PC / TC-INT-GW / TC-UT-RS / TC-INT-RS）

> 被测对象：`shared` 回放载荷编解码、`Gateway` 回放查询解析、`RecordStore` 实时帧累积切段与回放分片下发
> 对应用例设计：`tests/docs/playback_loop_用例.md`
> 测试代码：`tests/protocol/tst_payload_codec.cpp`、`tests/integration/tst_gateway.cpp`、`tests/unit/tst_recordstore.cpp`、`tests/integration/tst_recordstore_loop.cpp`
> 报告日期：2026-12-21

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
| 对端隔离 | 协议层纯标准库；单元用例不启网络，`QTemporaryDir` 隔离；集成用例进程内 `Gateway` 内置 `QTcpServer` 监听 `127.0.0.1:0`，`QTcpSocket` 主动连接本地回环，不连真实对端、不弹界面 |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 协议 `test_tst_payload_codec` | 18 个 gtest 用例（含本批新增 4 个） | 18 | 0 | 100% |
| 存储单元 `test_tst_recordstore` | 14 个 gtest 用例（含本批新增 4 个） | 14 | 0 | 100% |
| 存储回环 `test_tst_recordstore_loop` | 8 个 gtest 用例（3 条按新口径更新） | 8 | 0 | 100% |
| 网关 `test_tst_gateway` | 1 个测试目标（25 个 gtest 用例，回放查询用例按新口径更新） | 通过 | 0 | 100% |
| 全量 CTest 回归 | 24 个测试目标 | 24 | 0 | 100% |

全量回归明细（CTest）：

```
 1/24  unit/tst_crc16 ...................... Passed    0.02 sec
 2/24  unit/tst_codec ...................... Passed    0.02 sec
 3/24  unit/tst_sequence ................... Passed    0.02 sec
 4/24  protocol/tst_frame_codec ............ Passed    0.02 sec
 5/24  protocol/tst_command_code .......... Passed    0.02 sec
 6/24  protocol/tst_payload_codec .......... Passed    0.02 sec
 7/24  unit/tst_virtual_source ............. Passed    0.07 sec
 8/24  unit/tst_device_manager ............. Passed    0.14 sec
 9/24  unit/tst_frame_source_factory ....... Passed    0.07 sec
10/24  integration/tst_reporter ............ Passed    8.87 sec
11/24  integration/tst_session ............. Passed    1.15 sec
12/24  integration/tst_gateway ............. Passed    7.35 sec
13/24  integration/tst_device_session ...... Passed    0.54 sec
14/24  unit/tst_device_registry ............ Passed    0.03 sec
15/24  integration/tst_registry ............ Passed    0.92 sec
16/24  unit/tst_dispatcher ................. Passed    0.13 sec
17/24  integration/tst_dispatcher_loop ..... Passed    2.24 sec
18/24  unit/tst_recordstore ................. Passed    0.37 sec
19/24  integration/tst_recordstore_loop ... Passed    0.37 sec
20/24  unit/tst_alertcenter ................ Passed    0.14 sec
21/24  integration/tst_alertcenter_loop ..... Passed    0.63 sec
22/24  unit/tst_configcenter ................ Passed    0.08 sec
23/24  integration/tst_configcenter_loop ... Passed    1.09 sec
24/24  integration/tst_platform_assembly ... Passed    0.39 sec
100% tests passed, 0 tests failed out of 24
```

## 三、逐条用例结果

### 3.1 协议载荷往返（TC-PROTO-PC）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-PROTO-PC-014 | `PlaybackQueryRoundTrip` | 通过 | 查询载荷设备 / 通道 / 起止时间逐字段一致 |
| TC-PROTO-PC-015 | `PlaybackSegmentRoundTrip_MultiFrame` | 通过 | 分片头 8 字段一致；两帧时间戳 / 序号 / JPEG 字节逐条一致 |
| TC-PROTO-PC-016 | `PlaybackSegmentRoundTrip_Empty` | 通过 | 空段解析后片内帧数为 0，`recordId=0` 保留 |
| TC-PROTO-PC-017 | `PlaybackSegmentTruncated_FailsSafely` | 通过 | 末帧砍掉 5 字节后解析返回 `false`，不越界、不抛异常 |

### 3.2 网关回放查询解析（TC-INT-GW）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-GW-017 | `PlaybackQueryDispatched` | 通过 | 解析出真实 deviceId=3001、channel=1、起止时间 1734150000000 / 1734150060000，seq=24 |

### 3.3 存储缓冲切段与 flush（TC-UT-RS）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-UT-RS-009 | `FramesAccumulatedSegmentByCount` | 通过 | 120 帧触发帧数兜底落段，`frameCount=120`，读回 120 帧 |
| TC-UT-RS-010 | `PendingFlushedOnDeviceOffline` | 通过 | 未达阈值 3 帧离线后 flush 成尾段，`frameCount=3` |
| TC-UT-RS-011 | `EmptyBufferOfflineNoSegment` | 通过 | 空缓冲离线不产生空片段，检索为空 |
| TC-UT-RS-012 | `FramesSegmentByTimeWindow` | 通过 | 间隔 6s 跨窗切段，命中 2 段各 1 帧，跨窗帧另起新段 |

### 3.4 集成回放分片下发（TC-INT-RS）

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-RS-003 | `PlaybackQueryTriggersRetrieval` | 通过 | 命中两段后分片下发，片内帧总数 = 3，索引仍为两段 |
| TC-INT-RS-004 | `PlaybackQueryEmptyStore` | 通过 | 空库回 1 条空段（`recordId=0`、片内帧数 0） |
| TC-INT-RS-007 | `SegmentDispatchedOnPlaybackQuery` | 通过 | 命中一段含 2 帧，下发分片片内帧总数 = 2，与落盘一致 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| `QVector` 与 `std::vector` 不能直接赋值 | 编译报错，`seg.frames = fragments[i]` 无法把 `QList<PlaybackSegmentFrame>` 转成 `std::vector` | 分片缓冲用 `QVector`，而载荷结构 `frames` 是 `std::vector`，两类容器无隐式转换 | 改用 `seg.frames.assign(begin, end)` 逐元素拷贝 |
| 跨窗帧被并入旧段 | 时间窗用例只切出 1 段，应为 2 段 | 切段判断在追加当前帧之后，触发时把含当前帧的整段旧缓冲一起落盘，跨窗帧未另起新段 | 时间窗判断前移到追加之前：旧缓冲满窗先 flush，当前帧另起新段；容量兜底（帧数 / 字节）在追加后判定 |
| 旧用例按空载荷发查询被丢弃 | 网关 / 存储回环回放用例 `waitUntil` 超时 | 新契约查询载荷需解析 21 字节（设备 / 通道 / 起止时间），空载荷解析失败被丢弃，不再分发信号 | 测试桩按 `serializePlaybackQuery` 组包；旧"不下发分段帧"用例改写为"命中后分片下发"，断言片内帧总数与空段 |
| 帧文件元数据缺失 | 回放分片需要片内帧时间戳 / 序号 | 既有 `.dat` 只存长度前缀 + JPEG 字节，未保留 ts / seq | 帧条目升级为 `ts(8)+seq(4)+len(4)+jpeg`，内部读写带元数据；公共 `loadFrames` 仍按字节映射，既有字节级断言不受影响 |

## 五、覆盖边界（本批不计入测试结论）

- **大帧多片拆分**：60KB 上限跨片归组在小帧回环按容量边界验证；超大单帧（超 60KB）不拆片，极端码流留后续联调。
- **分片乱序 / 丢片重传**：本期单线程本地回环，不模拟网络丢包与乱序；补片与重传留客户端联调批次。
- **过期片段自动清理**：不做，库内片段不做淘汰策略。
- **多线程并发读写**：库访问已加互斥保护，并发竞争自检随 `TC-THREAD` 阶段补。
- **三进程真实闭环**：留 `TC-E2E`，真实采集端 / 客户端进程落地后补。

## 六、结论

W5 约定的回放查询 / 分片载荷字节往返、网关查询时间戳解析、实时帧按时间窗 / 帧数 / 字节兜底切段、离线与停止 flush 尾段、空缓冲不落盘、命中片段分片下发、空段兜底提示，全部验证通过；既有 shared / 帧源 / 协议 / DeviceManager / Reporter / Session / Gateway / DeviceSession / Registry / Dispatcher / AlertCenter / ConfigCenter / 装配层用例无回归，全量 24/24 通过。
