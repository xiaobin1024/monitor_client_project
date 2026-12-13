# VirtualSource 单元测试报告（TC-UT）

> 被测对象：`device_simulator` 的 `VirtualSource`（`device_simulator/include/device_simulator/virtual_source.h`）
> 对应用例设计：`tests/docs/virtual_source_用例.md`
> 测试代码：`tests/unit/tst_virtual_source.cpp`
> 报告日期：2026-12-13

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Gui） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |
| 离屏设置 | 测试进程内 `QGuiApplication` + `QT_QPA_PLATFORM=offscreen`，不弹窗、不依赖显示器 |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 本次新增 `test_tst_virtual_source` | 7 个 gtest 用例 | 7 | 0 | 100% |
| 全量 CTest 回归 | 6 个测试目标 | 6 | 0 | 100% |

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

## 三、逐条用例结果

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-UT-VS-001 | `FrameSizeAndFormat` | 通过 | 帧宽 320、高 240、`Format_RGB888`，图像非空 |
| TC-UT-VS-002 | `TypeIsVirtual` | 通过 | `type()` 返回 `SourceType::Virtual` |
| TC-UT-VS-003 | `ReadyStateFlipsWithStartStop` | 通过 | 启动前 `isReady()==false`，启动后 `true`，停止后 `false` |
| TC-UT-VS-004 | `FrameIndexIncrements` | 通过 | 起始序号 0，取帧后 1、2，严格自增 |
| TC-UT-VS-005 | `ChannelColorPalette` | 通过 | 通道 0 绿、1 蓝；通道 5 取模 `5%4=1` 同蓝 |
| TC-UT-VS-006 | `FramesAreIndependent` | 通过 | 改写一帧不影响另一帧，缓冲不共享 |
| TC-UT-VS-007 | `SetChannelColorUpdatesBackground` | 通过 | 运行时改色后新帧底色为橙色 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 测试进程启动即崩溃（退出码 `0xC0000409`），首个用例未能执行 | gtest_main 未创建 Gui 应用实例，`QPainter`/字体初始化缺少 `QGuiApplication`；且 Qt 离屏平台插件未随测试目标部署 | 测试改为自带 `main`，创建离屏 `QGuiApplication`；CMake 在 POST_BUILD 自动部署 `qoffscreen.dll` 到测试 exe 的 `platforms/` 目录 | 已固化进 `tests/CMakeLists.txt`，干净重建可复现，无需手动拷贝 |

## 五、覆盖边界（本批不计入测试结论）

- 帧率节流 / 定时取帧节奏：`m_fps` 暂存，采集线程与定时器接入后补；
- 摄像头源 `CameraSource`：枚举、打开、线程读帧、降级虚拟源，属后续模块用例；
- 帧内文字（设备号 / 时间戳）像素级内容校验：本批只校验尺寸、底色、序号与独立性；
- 多线程并发取帧：随线程模型落地后补 `TC-THREAD` 用例；
- 业务结构体 ↔ 载荷字节转换：待 W3 载荷层补齐后补协议往返用例。

## 六、结论

`VirtualSource` 本批约定的行为（尺寸格式、源类型、就绪状态、序号自增、配色取模、帧独立性、运行时改色）全部验证通过；既有 shared 单元与协议用例无回归。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
