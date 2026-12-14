# DeviceManager 单元测试报告（TC-UT）

> 被测对象：`device_simulator` 的 `DeviceManager`（`device_simulator/include/device_simulator/device_manager.h`）
> 对应用例设计：`tests/docs/device_manager_用例.md`
> 测试代码：`tests/unit/tst_device_manager.cpp`
> 报告日期：2026-12-14

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Core） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 本次新增 `test_tst_device_manager` | 10 个 gtest 用例 | 10 | 0 | 100% |
| 全量 CTest 回归 | 8 个测试目标 | 8 | 0 | 100% |

全量回归明细（CTest）：

```
1/8  unit/tst_crc16 ............... Passed
2/8  unit/tst_codec ............... Passed
3/8  unit/tst_sequence ............ Passed
4/8  protocol/tst_frame_codec ..... Passed
5/8  protocol/tst_command_code ..... Passed
6/8  protocol/tst_payload_codec ... Passed
7/8  unit/tst_virtual_source ....... Passed
8/8  unit/tst_device_manager ....... Passed
100% tests passed, 0 tests failed out of 8
```

## 三、逐条用例结果

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-UT-DM-001 | `AddAndQuery` | 通过 | 新增后 `contains` 为真、`count=1`，查回字段与录入一致 |
| TC-UT-DM-002 | `DuplicateIdUpdatesInPlace` | 通过 | 同 deviceId 重复添加为覆盖更新，`count` 仍为 1，内容为新值 |
| TC-UT-DM-003 | `RemoveDevice` | 通过 | 移除指定设备后数量减一，被移除设备不存在，另一条字段不变 |
| TC-UT-DM-004 | `RemoveMissingIsNoOp` | 通过 | 移除不存在设备为空操作，数量与原有设备不变 |
| TC-UT-DM-005 | `UpdateHeartbeat` | 通过 | 心跳时间戳刷新为新值 |
| TC-UT-DM-006 | `AlarmFlagSetAndClear` | 通过 | 置位 `alarmFlag=1`，清位 `alarmFlag=0` |
| TC-UT-DM-007 | `MissingDeviceReturnsDefault` | 通过 | 查不存在设备返回 `deviceId=0` 的默认值，`contains` 为假 |
| TC-UT-DM-008 | `DevicesAreCopyInOrder` | 通过 | 目录条目顺序与录入一致；改动返回向量不回写内部表 |
| TC-UT-DM-009 | `ClearEmptiesTable` | 通过 | `clear` 后数量为 0、目录为空 |
| TC-UT-DM-010 | `UpdateMissingIsNoOp` | 通过 | 对不存在设备更新心跳 / 告警标志为空操作，不创建条目 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 测试目标链接失败 `LNK2019: 无法解析的外部符号 main` | `test_tst_device_manager.exe` 链接期找不到 `main` | 测试用例未自带 `main`，但目标只链了 `GTest::gtest`，未链提供入口的 `GTest::gtest_main` | CMake 链接补上 `GTest::gtest_main`，重新编译通过 |

## 五、覆盖边界（本批不计入测试结论）

- 多线程并发读写：`QMutex` 已加锁，并发竞争自检随 `TC-THREAD` 阶段补；
- 设备表与 Reporter 上报、注册 / 心跳链路的协作：后续 `TC-INT` 以 mock 平台回环覆盖；
- 设备在线 / 离线状态流转：由心跳超时判定在平台侧完成，本批只校验表内字段读写。

## 六、结论

`DeviceManager` 本批约定的设备增删改查、心跳刷新、告警标志置清、目录拷贝与空操作安全全部验证通过；既有 shared / 帧源 / 协议用例无回归。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
