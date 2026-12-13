# CameraSource 测试报告（TC-EX / TC-THREAD 本机手工走查）

> 被测对象：`device_simulator` 的 `CameraSource`（`device_simulator/include/device_simulator/camera_source.h`）
> 对应用例设计：`tests/docs/camera_source_手工验证.md`（CS-MAN 场景清单）
> 测试代码：`tests/manual/tst_camera_source.cpp`
> 报告日期：2026-12-13

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Gui + Multimedia） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 执行方式 | 手动运行 `test_tst_camera_source.exe`（该目标由 `BUILD_CAMERA_TESTS=ON` 编译，**刻意不注册 CTest、不进 CI**）；全量回归另跑 `ctest --test-dir build -C Release` |
| 平台 / 插件 | 走默认 windows 平台（非 offscreen，无头平台枚举不到设备）；CMake `POST_BUILD` 自动部署 `qwindows.dll` 平台插件与 `windowsmediaplugin.dll` Multimedia 后端插件 |
| 本机摄像头 | `Integrated Camera`、`Integrated IR Camera`（`QMediaDevices::videoInputs()` 枚举到 2 路） |

## 二、结果汇总

| 范围 | 用例 / 目标数 | 通过 | 跳过 | 失败 | 说明 |
|---|---|---|---|---|---|
| 本次 `test_tst_camera_source`（手动跑） | 9 个 gtest 用例 | 6 | 3 | 0 | 跳过项为环境不满足，未形成有效结论，不计失败 |
| 全量 CTest 回归 | 6 个测试目标 | 6 | 0 | 0 | 既有 shared 单元 / 协议用例与 VirtualSource 无回归 |

全量回归明细（CTest）：

```
1/6  unit/tst_crc16 ............... Passed
2/6  unit/tst_codec ............... Passed
3/6  unit/tst_sequence ............ Passed
4/6  protocol/tst_frame_codec ...... Passed
5/6  protocol/tst_command_code ..... Passed
6/6  unit/tst_virtual_source ....... Passed
100% tests passed, 0 tests failed out of 6
```

manual 用例运行结果（exe 控制台）：

```
[CameraTest] platform=windows cameraCount=2
  - Integrated Camera
  - Integrated IR Camera
[CameraTest] real frame 1280x720 format=18
[==========] 9 tests from 1 test suite ran.
[  PASSED  ] 6 tests.
[  SKIPPED ] 3 tests
```

## 三、逐条用例结果

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| CS-MAN-001 | `InitialStateBeforeStart` | 通过 | 构造后未启动：`isDegraded=false`、`type=Camera`、`isReady=false`、`nextFrame()` 为空 |
| CS-MAN-009 | `StopBeforeStartIsSafe` | 通过 | 未 `start()` 直接 `stop()` 不崩溃，仍未就绪、帧为空 |
| CS-MAN-009 | `StopIsIdempotent` | 通过 | 连续两次 `stop()` 幂等、不残留运行态，不崩溃 |
| CS-MAN-009 | `DestructorWithoutStartIsSafe` | 通过 | 未启动对象离开作用域析构，不崩溃 |
| CS-MAN-002 | `AvailableCamerasListSucceeds` | 通过 | 枚举调用不崩溃，返回本机 2 路设备（Integrated Camera / Integrated IR Camera） |
| CS-MAN-004 | `RealFrameFromCamera` | 通过 | 等待首帧约 1.4s；未降级、`type=Camera`、就绪；帧非空、`1280×720`、格式非 Invalid（`format=18`） |
| CS-MAN-003 | `DegradesWhenNoCamera` | 跳过 | 本机有摄像头，无设备降级场景不可复现，`GTEST_SKIP` |
| CS-MAN-005 | `OccupiedCameraFallsBackToVirtual` | 跳过 | 未处于外部占用场景，`GTEST_SKIP`；占用 / 不可用降级待真机走查 |
| CS-MAN-007 | `DegradedFramesAreIndependent` | 跳过 | 本机有摄像头，无法复现降级态，`GTEST_SKIP` |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 首轮枚举不到摄像头、也不弹系统权限框 | `videoInputs()` 返回空，测试进程未触发权限确认 | exe 目录只部署了 Qt 运行时 DLL，缺 Multimedia 后端插件 `windowsmediaplugin.dll`（及平台插件 `qwindows.dll`），后端未加载 → 无可用后端；并非摄像头被占用或隐私被拒 | 已在 `tests/CMakeLists.txt` 与 `device_simulator/CMakeLists.txt` 的 `POST_BUILD` 自动部署两类插件；部署后枚举恢复为 2 路，干净重建可复现，无需手动拷贝 |

## 五、覆盖边界（本批不计入测试结论）

- **CS-MAN-005 占用 / 不可用降级**：外部程序占住摄像头后是否进入降级、兜底帧非空；其中"占用不释放再次启动采集端"的二次启动断言本轮先不测。实测约束：同一进程内先后创建两个 `QCamera` 绑定同一设备，两者均 `active=1`、`error=0`（Windows MF 允许同进程多实例共享），故**无法在测试进程内部自行占用摄像头复现打开失败**，占用只能由外部独占进程制造；
- **CS-MAN-006 停止后真机释放**：出帧 / 降级态下相机 / session / sink 指针释放、缓冲清空、无重复 `start` 残留，需调试器 / 日志观察（未启动场景的生命周期安全已由 CS-MAN-009 覆盖）；
- **CS-MAN-007 正常态帧独立**：摄像头帧缓冲不共享可写数据；降级态兜底帧独立用例因环境不满足跳过；
- **CS-MAN-008 运行中出错降级**：运行中拔出 / 占用触发 `errorOccurred` 转降级、兜底持续出帧，需真机运行中外部触发；
- **无帧超时看门狗**：后端不报错但一直不出帧时，当前尚无超时判死与自动降级，随稳定性阶段补；
- **采集线程隔离与多路并发**：当前帧缓冲由 `QMutex` 保护，`QCamera` 帧回调在 Multimedia 内部线程；独立采集线程、多路并发压测、退出时线程完整释放随 `TC-THREAD` 阶段补；
- **Debug 插件部署**：当前插件口径先覆盖 Release，Debug 插件名（`windowsmediaplugind.dll` / `qwindowsd.dll`）待补；
- **摄像头硬件兼容性 / 分辨率 / 格式协商**：本期只验证可枚举、可安全启停、可降级，不做格式与分辨率矩阵。

## 六、结论

`CameraSource` 本批在本机可稳定断言的行为——初始态、枚举只读、真实取帧（`1280×720` 有效帧）、未启动场景下的停止与析构生命周期安全——全部验证通过；既有 shared 单元 / 协议用例与 VirtualSource 无回归。占用降级、运行中断流降级、真机出帧态资源释放等项按手工清单（`camera_source_手工验证.md`）在真机环境走查，未在本批写成"假通过"断言。manual 测试不进 CTest / CI，仅本机显式 `-DBUILD_CAMERA_TESTS=ON` 编译后手动运行。
