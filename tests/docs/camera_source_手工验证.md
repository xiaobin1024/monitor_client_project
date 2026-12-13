# CameraSource 手工验证清单（TC-EX / TC-THREAD 走查）

> 被测对象：`device_simulator` 的 `CameraSource`（`device_simulator/include/device_simulator/camera_source.h`）
> 接口契约：`docs/类与接口设计.md` 1.3 `CameraSource`；帧源抽象见同节 1.1 `IFrameSource`
> 层级：摄像头枚举 / 打开 / 取帧 / 自动降级，属异常与稳定性（`TC-EX`）、线程隔离（`TC-THREAD`）走查项
> **自动化口径**：本类依赖本机摄像头外设，无摄像头 / CI 环境不可复现。测试源码位于 `tests/manual/tst_camera_source.cpp`，由 CMake 开关 `BUILD_CAMERA_TESTS`（默认 `OFF`）控制编译；**刻意不调用 `add_test()`，不注册进 CTest、不进 CI**，仅本机显式开启后手动运行。环境不满足的用例以 `GTEST_SKIP()` 跳过，不写"假通过"断言，结论不并入自动化通过数。

## 一、被测行为摘要

`CameraSource` 实现 `IFrameSource`，内部经 Qt Multimedia（`QCamera` / `QMediaCaptureSession` / `QVideoSink`）枚举本机摄像头并取帧，转成独立 `QImage` 缓冲；枚举为空、默认设备缺失或打开出错时，内部回退 `VirtualSource` 兜底，并发出降级信号。

| 方法 / 信号 | 被测行为 |
|---|---|
| `start()` | 枚举摄像头；可用则打开相机取帧；不可用则进入降级态并启动兜底虚拟源 |
| `stop()` | 停相机、释放 session / sink、清空帧缓冲，停止兜底源 |
| `nextFrame()` | 正常态返回缓冲内最新帧（深拷贝）；降级态返回虚拟源帧 |
| `type()` | 正常态 `SourceType::Camera`；降级态 `SourceType::Virtual` |
| `isReady()` | 正常态：运行且已有帧；降级态：兜底源就绪 |
| `availableCameras()` | 列出本机摄像头 `description`（静态） |
| `isDegraded()` | 是否已降级为虚拟源 |
| 信号 `degradedToVirtual(deviceId, channel, reason)` | 进入降级时发出，携带设备号、通道号与失败原因 |

## 二、手工验证场景

> 状态分三档，每条用例只对应一种结果：
>
> - **✅ 已测试通过**：本机实跑并断言通过，形成有效结论；
> - **⏭ 已测试跳过**：用例已执行，但环境不满足被 `GTEST_SKIP`，未形成有效结论；
> - **⬜ 未测试**：无有效断言，或需真机 / 主流程场景，尚未走查。
>
> 注：首轮因缺 Multimedia 后端插件导致枚举为空，当时跑过的降级 / 帧独立记录属于"后端未加载"的假环境，**不作为有效通过**；插件补齐后本机实跑结果以本节为准。

### 2.1 已测试通过（本机实跑）

| 编号 | 场景与预期结果 | gtest 用例 | 结果 |
|---|---|---|---|
| CS-MAN-001 | 构造后、`start()` 前初始态：`isDegraded()=false`、`type()=Camera`、`isReady()=false`、`nextFrame()` 为空 | `InitialStateBeforeStart` | ✅ 通过 |
| CS-MAN-002 | 摄像头枚举：`availableCameras()` 调用不崩溃，返回本机设备列表 | `AvailableCamerasListSucceeds` | ✅ 通过，枚举到 2 路（Integrated Camera / Integrated IR Camera） |
| CS-MAN-004 | 真实取帧：打开默认摄像头后 `isReady()=true`；`nextFrame()` 非空、尺寸有效；`type()=Camera`、`isDegraded()=false` | `RealFrameFromCamera` | ✅ 通过，实测帧 `1280×720`、格式有效，等待首帧约 1.4s |
| CS-MAN-009 | 生命周期安全（未启动场景）：未 `start()` 直接 `stop()` 不崩溃、`isReady()=false`、帧为空；连续两次 `stop()` 幂等；未启动对象析构不崩溃 | `StopBeforeStartIsSafe` / `StopIsIdempotent` / `DestructorWithoutStartIsSafe` | ✅ 通过 |

### 2.2 已测试跳过（环境不满足，未形成有效结论）

| 编号 | 场景与预期结果 | gtest 用例 | 结果 |
|---|---|---|---|
| CS-MAN-003 | 无设备降级自动化分支：无设备时 `isDegraded()=true`、`type()=Virtual`、兜底帧非空 | `DegradesWhenNoCamera` | ⏭ 跳过：本机有摄像头，用例 `GTEST_SKIP`，降级分支未在本机复现 |

### 2.3 未测试（真机 / 主流程走查）

| 编号 | 场景与预期结果 | 对应 gtest | 结果 |
|---|---|---|---|
| CS-MAN-005 | 占用 / 不可用降级，分两次走查：① 先启动**外部**视频程序占住默认摄像头并保持不退出，再启动采集端，观察是否打开失败并进入降级态；② 保持外部占用不释放，再次启动采集端并断言已切换到虚拟源兜底帧、不崩溃。预期 `isDegraded()=true`、`type()=Virtual`、信号 `reason` 非空、`nextFrame()` 返回兜底帧。实测：同进程内再 `new` 一个 `QCamera` 占不住设备（后端允许同进程多实例共享），故占用只能由外部独占进程制造，不能在本测试进程内自占 | `OccupiedCameraFallsBackToVirtual` | ⬜ 未测试 |
| CS-MAN-006 | 停止后资源释放（真机 / 出帧态观察）：`stop()` 后相机 / session / sink 指针释放、帧缓冲清空、无重复 `start` 残留；未启动场景的生命周期安全见 CS-MAN-009 | 无（私有指针不可直接断言） | ⬜ 未测试（需调试器 / 日志观察） |
| CS-MAN-007 | 帧缓冲独立性：两次取帧不共享可写缓冲，改写 A 不影响 B（覆盖正常态摄像头帧与降级态兜底帧） | `DegradedFramesAreIndependent` | ⬜ 未测试 |
| CS-MAN-008 | 运行中出错降级：运行中拔出 / 占用触发 `errorOccurred`，转入降级、兜底持续出帧、不崩溃 | 无（需运行中外部触发） | ⬜ 未测试 |

> 缺口备注：若设备被占用 / 异常但后端不报错、一直不出帧，当前尚无"无帧超时看门狗"自动降级（见第四节）。
>
> 实测结论（2026-12-13）：同一进程内先后创建两个 `QCamera` 绑定同一默认摄像头，两者均 `active=1`、`error=0`，Windows MF 后端允许同进程多实例共享设备；因此**无法在测试进程内部自行占用摄像头来复现打开失败**，占用拒绝只能由另一个外部独占进程触发。

## 三、执行入口与方式

### 3.1 gtest 本机手工测试（`tests/manual/tst_camera_source.cpp`）

测试目标默认不编译、不注册 CTest。本机需要时显式开启开关：

```powershell
# 配置（开启摄像头手工测试）
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON `
  -DBUILD_CAMERA_TESTS=ON `
  -DCMAKE_TOOLCHAIN_FILE=D:/Projects/gettest/vcpkg/scripts/buildsystems/vcpkg.cmake

# 仅编译该目标
cmake --build build --config Release --target test_tst_camera_source

# 手动运行（不经过 ctest）
.\build\bin\tests\Release\test_tst_camera_source.exe
```

- 占用场景配合：先由外部程序占住摄像头并保持不退出，再设 `$env:MONITOR_CAMERA_OCCUPIED="1"` 后运行 exe（走查步骤见 CS-MAN-005）；
- 环境不满足的用例自动 `GTEST_SKIP()`，不计失败；
- **插件前提**：CMake `POST_BUILD` 会自动部署 windows 平台插件 `qwindows.dll` 与 Multimedia 后端插件 `windowsmediaplugin.dll` 到 exe 目录；缺后端插件会导致枚举为空且不弹权限框（首轮实测根因）。摄像头测试走默认 windows 平台，**不能用 offscreen**（无头平台枚举不到设备）；
- 恢复默认（不编摄像头测试）：重新配置时去掉 `-DBUILD_CAMERA_TESTS=ON` 即可，CTest 清单不含该目标。

### 3.2 主流程走查

- 当前 `device_simulator/src/main.cpp` 仍为骨架入口，尚未接入帧源管理；**本批不把调试代码写入入库的 `main.cpp`**。
- 手工走查两种方式（择一）：
  1. 临时在 `main.cpp` 增加一段构造 `CameraSource`、跑事件循环、打印状态与帧信息的调试代码，本机验证后丢弃；
  2. 待 W3 `DeviceManager` 落地、帧源接入后，在采集端主流程中随多路预览一并走查。
- 主工程编译命令（与采集端一致）：

```powershell
cmake --build build --config Release --target device_simulator
```

## 四、覆盖边界（本批不计入测试结论）

- **无帧超时降级看门狗**：当前仅在后端"报错"时触发降级；若设备被占用 / 异常但后端不报错、一直不出帧，尚无超时判死与自动降级，随稳定性阶段补；
- **帧率节流 / 定时取帧节奏**：`m_fps` 暂存，采集线程与定时器接入后再补；
- **采集线程隔离与多路并发**：当前帧缓冲由 `QMutex` 保护，`QCamera` 帧回调在 Multimedia 内部线程；独立采集线程、多路并发压测、退出时线程完整释放，随 `TC-THREAD` 阶段补；
- **帧内文字像素级校验**：摄像头帧不逐像素比对内容；
- **Debug 构建的 Multimedia 平台插件部署**：当前测试插件部署口径先覆盖 Release，Debug 跑通后再补；
- **摄像头硬件兼容性 / 分辨率 / 格式协商**：本期只验证可枚举、可取帧、可降级，不做格式与分辨率矩阵。

## 五、结果记录

- 验证日期：2026-12-13
- 机器 / 摄像头型号：`Integrated Camera`、`Integrated IR Camera`（设备管理器状态 OK）；Qt Multimedia `QMediaDevices::videoInputs()` 枚举到 **2 路**
- **首轮枚举为空的根因（已定位并修复）**：exe 目录只部署了 Qt 运行时 DLL，缺 Multimedia 后端插件 `windowsmediaplugin.dll`（及 windows 平台插件 `qwindows.dll`），后端未加载 → 无可用后端 → 枚举为空、也不触发系统权限弹窗；**并非摄像头被占用或隐私权限被拒**。已在 CMake `POST_BUILD` 自动部署两类插件，部署后枚举恢复为 2 路
- gtest 本机运行结果（2026-12-13，插件补齐后）：
  - **✅ 通过 6 个**：`InitialStateBeforeStart`（CS-MAN-001）、`AvailableCamerasListSucceeds`（CS-MAN-002，枚举到 2 路）、`RealFrameFromCamera`（CS-MAN-004，`1280×720` 有效帧）、`StopBeforeStartIsSafe` / `StopIsIdempotent` / `DestructorWithoutStartIsSafe`（CS-MAN-009）；
  - **⏭ 跳过 3 个**：`DegradesWhenNoCamera`（CS-MAN-003）、`OccupiedCameraFallsBackToVirtual`（CS-MAN-005）、`DegradedFramesAreIndependent`（CS-MAN-007），本机有摄像头 / 未处外部占用，场景不可复现，按预期 `GTEST_SKIP`；
  - **⬜ 未测试**：占用 / 不可用降级（CS-MAN-005）、停止后真机资源释放（CS-MAN-006）、正常态帧独立性（CS-MAN-007）、运行中出错降级（CS-MAN-008）。
- 总体结论：枚举与真实出帧路径已在本机打通；降级、帧独立、资源释放等项仍待真机 / 后续阶段验证
- 遗留问题与后续补测项：
  - 无帧超时看门狗（后端不报错但不出帧时的自动降级）待稳定性阶段补；
  - 独立采集线程隔离、多路并发压测随 `TC-THREAD` 阶段补；
  - Debug 构建的后端 / 平台插件名（`windowsmediaplugind.dll` / `qwindowsd.dll`）部署口径待补
