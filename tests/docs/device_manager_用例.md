# DeviceManager 单元测试用例设计（TC-UT）

> 被测对象：`device_simulator` 的 `DeviceManager`（`device_simulator/include/device_simulator/device_manager.h`）
> 接口契约：`docs/类与接口设计.md` 1.4 `DeviceManager`；设备结构见 `shared` 契约 4.1
> 层级前缀：`TC-UT`（纯逻辑单元测试，不启网络、不弹界面、不依赖摄像头外设）
> 执行方式：随 `ctest` 运行，目标 `test_tst_device_manager`，用例文件 `tests/unit/tst_device_manager.cpp`

## 一、被测行为摘要

`DeviceManager` 用互斥锁保护一份设备表（`std::vector<monitor::Device>`），提供设备注册 / 更新、移除、心跳时间戳刷新、告警标志置清、单条查询、全量目录、存在性判断与清空。`deviceId` 为主键；同 `deviceId` 重复 `addDevice` 为覆盖更新，不追加重复条目。

| 方法 | 被测行为 |
|---|---|
| `addDevice` | 存在则覆盖更新，不存在则追加 |
| `removeDevice` | 按 `deviceId` 移除；不存在为空操作 |
| `updateHeartbeat` | 刷新最后心跳时间戳；不存在为空操作 |
| `setAlarmFlag` | 置 / 清告警标志；不存在为空操作 |
| `device` | 查单条；不存在返回 `deviceId=0` 的无效默认值 |
| `devices` | 返回全量目录拷贝 |
| `contains` | 是否存在 |
| `clear` / `count` | 清空表 / 当前数量 |

## 二、用例清单

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-UT-DM-001 | 新增设备可查询 | 空表 | ① `addDevice` 一条设备；② `contains`、`count`、`device` 读取 | `contains==true`、`count==1`；查回的设备字段与录入一致 |
| TC-UT-DM-002 | 重复 deviceId 为更新不追加 | 已录入设备 A（deviceId=1001，fps=10） | 再 `addDevice` 同 deviceId 的 B（fps=15、改名） | `count` 仍为 1；查回内容为 B 的新字段，不出现重复条目 |
| TC-UT-DM-003 | 移除指定设备 | 已录入两条设备 | `removeDevice` 其中一条 | `count==1`；被移除设备 `contains==false`；另一条仍在且字段不变 |
| TC-UT-DM-004 | 移除不存在设备为空操作 | 空表 / 单条 | `removeDevice` 一个不存在的 deviceId | 不崩溃，数量与原有设备不变 |
| TC-UT-DM-005 | 刷新心跳时间戳 | 已录入设备 | `updateHeartbeat` 为新时间戳后读 `device().lastHeartbeat` | 心跳时间戳更新为新值 |
| TC-UT-DM-006 | 告警标志置清 | 已录入设备 | 先 `setAlarmFlag(true)` 读标志；再 `setAlarmFlag(false)` 读标志 | 置位后 `alarmFlag==1`；清位后 `alarmFlag==0` |
| TC-UT-DM-007 | 查不存在设备返回无效默认值 | 空表 | 调 `device(999)` | 返回默认 `Device`，`deviceId==0`；`contains(999)==false` |
| TC-UT-DM-008 | 全量目录为拷贝且顺序一致 | 已录入两条（1001、1002） | ① 取 `devices()`；② 校验条目数与顺序；③ 改返回向量中的条目 | 表内两条顺序与录入一致；改动返回向量不影响内部表 |
| TC-UT-DM-009 | clear 清空设备表 | 已录入两条 | `clear()` 后读 `count` 与 `devices()` | `count==0`，目录为空 |
| TC-UT-DM-010 | 不存在设备的心跳 / 告警更新为空操作 | 空表 | 对不存在 deviceId 调 `updateHeartbeat`、`setAlarmFlag` | 不崩溃，表仍为空，无条目被创建 |

## 三、覆盖边界（本批不计入测试结论）

- 多线程并发读写：`QMutex` 已加锁，并发竞争自检随 `TC-THREAD` 阶段补；
- 设备表与 Reporter 上报、注册 / 心跳链路的协作：后续 `TC-INT` 以 mock 平台回环覆盖；
- 设备在线 / 离线状态流转：由心跳超时判定在平台侧完成，本批只校验表内字段读写。
