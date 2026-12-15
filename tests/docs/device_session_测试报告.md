# DeviceSession 集成测试报告（TC-INT）

> 被测对象：`device_simulator` 的 `DeviceSession`（`device_simulator/include/device_simulator/device_session.h`）
> 对应用例设计：`tests/docs/device_session_用例.md`
> 测试代码：`tests/integration/tst_device_session.cpp`
> 报告日期：2026-12-15

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Core / Gui / Multimedia / Network / Test） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 本次新增 `test_tst_device_session` | 4 个 gtest 用例 | 4 | 0 | 100% |
| 全量 CTest 回归 | 11 个测试目标 | 11 | 0 | 100% |

全量回归明细（CTest）：

```
 1/11  unit/tst_crc16 ............... Passed
 2/11  unit/tst_codec ............... Passed
 3/11  unit/tst_sequence ............ Passed
 4/11  protocol/tst_frame_codec ..... Passed
 5/11  protocol/tst_command_code ..... Passed
 6/11  protocol/tst_payload_codec ... Passed
 7/11  unit/tst_virtual_source ....... Passed
 8/11  unit/tst_device_manager ....... Passed
 9/11  unit/tst_frame_source_factory . Passed
10/11  integration/tst_reporter ...... Passed
11/11  integration/tst_device_session . Passed
100% tests passed, 0 tests failed out of 11
```

## 三、逐条用例结果

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-INT-DS-001 | `OnlineAfterRegisterOk` | 通过 | 桩回 `RegisterAck(Ok)` 后触发 `online`，`isStreaming()==true`；帧源已启动且类型为 Virtual |
| TC-INT-DS-002 | `FrameUploadedAndDecodable` | 通过 | 桩侧收到 `FrameReport`；帧头 `deviceId/channel` 一致；载荷 `frameSeq` 从 1 起；JPEG 非空且可反解为 320×240 `QImage` |
| TC-INT-DS-003 | `StopsCaptureAfterDisconnect` | 通过 | 桩断开后触发 `offline`，`isStreaming()==false`；等待一个采集周期以上，桩侧不再收到新 `FrameReport` |
| TC-INT-DS-004 | `NoUploadWhenRegisterRejected` | 通过 | 桩回 `BadParam` 后触发 `registerFailed`，`isStreaming()==false`；窗口内桩侧无 `FrameReport` |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| 测试目标编译失败 `C1083: 无法打开 QCamera` | 编入 `camera_source.cpp` 后编译缺摄像头头 | 测试目标未链接 Multimedia 组件 | 补 `Qt6::Multimedia` 链接与 `find_package` 组件 |
| 链接失败 `LNK2001/2019`：`CameraSource` 的 `metaObject / qt_metacast / qt_metacall / degradedToVirtual` | moc 符号缺失 | `camera_source.h` 未显式列入测试目标源文件，AUTOMOC 未扫描其 `Q_OBJECT` | 把头文件加入测试目标源列表，重新编译通过 |
| DS-002 桩侧 3 秒内收不到任何上行帧 | 采集定时器已启动但桩无 `FrameReport` | 测试目录未部署 `imageformats/qjpeg.dll`，`QImageWriter` 写 JPEG 失败返回空字节，帧被静默跳过 | 测试目标与主工程均补 `qjpeg.dll` 的 POST_BUILD 部署；补后用例通过 |

## 五、覆盖边界（本批不计入测试结论）

- 帧源内部取帧节奏、帧独立性、摄像头真实取帧与降级：由 `TC-UT` 虚拟源用例与 `manual` 摄像头走查覆盖；
- Reporter 组帧 / 拆包 / CRC / 心跳 / 告警配对补发：由 `TC-INT-RP` 回环用例覆盖；
- 多路并发采集、配置 / 指令生效、片段落盘与回放：随后续阶段补；
- 三进程真实闭环（采集端 ↔ platform_server ↔ monitor_client）：留 `TC-E2E`，平台进程落地后补。

## 六、结论

`DeviceSession` 本批约定的装配身份一致、注册成功联动采集、采集上行帧闭环可反解、断连停采、注册拒绝不上行全部验证通过；既有 shared / 帧源 / 设备表 / 工厂 / Reporter 协议用例无回归。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
