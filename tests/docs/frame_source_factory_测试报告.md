# FrameSourceFactory 单元测试报告（TC-UT）

> 被测对象：`device_simulator` 的 `FrameSourceFactory`（`device_simulator/include/device_simulator/frame_source_factory.h`）
> 对应用例设计：`tests/docs/frame_source_factory_用例.md`
> 测试代码：`tests/unit/tst_frame_source_factory.cpp`
> 报告日期：2026-12-15

## 一、测试环境

| 项 | 配置 / 版本 |
|---|---|
| 操作系统 | Windows 10.0.26200（x64） |
| 编译器 | MSVC（VS2022，19.43） |
| CMake | 3.31.5 |
| Qt | 6.6.3（msvc2019_64，Gui / Multimedia） |
| 测试框架 | GoogleTest 1.17.0（vcpkg x64-windows，动态 /MD） |
| 构建类型 | Release |
| 执行方式 | CTest（`ctest --test-dir build -C Release --output-on-failure`） |

## 二、结果汇总

| 范围 | 测试目标 / 用例数 | 通过 | 失败 | 通过率 |
|---|---|---|---|---|
| 本次新增 `test_tst_frame_source_factory` | 3 个 gtest 用例 | 3 | 0 | 100% |
| 全量 CTest 回归 | 10 个测试目标 | 10 | 0 | 100% |

全量回归明细（CTest）：

```
 1/10  unit/tst_crc16 ............... Passed
 2/10  unit/tst_codec ............... Passed
 3/10  unit/tst_sequence ............ Passed
 4/10  protocol/tst_frame_codec ..... Passed
 5/10  protocol/tst_command_code ..... Passed
 6/10  protocol/tst_payload_codec .... Passed
 7/10  unit/tst_virtual_source ....... Passed
 8/10  unit/tst_device_manager ....... Passed
 9/10  unit/tst_frame_source_factory  Passed
10/10  integration/tst_reporter ...... Passed
100% tests passed, 0 tests failed out of 10
```

## 三、逐条用例结果

| 用例编号 | gtest 用例 | 结果 | 校验要点 |
|---|---|---|---|
| TC-UT-FSF-001 | `CreatesVirtualSource` | 通过 | Virtual 配置返回非空、`type()==Virtual`；`start()` 后 `nextFrame()` 返回非空 `QImage` |
| TC-UT-FSF-002 | `FallsBackToVirtualForFileType` | 通过 | 未实现的 File 类型回退虚拟源兜底，返回非空、`type()==Virtual`，不抛异常 |
| TC-UT-FSF-003 | `CreatesCameraSourceInstance` | 通过 | Camera 配置造出摄像头源实例、非空；未 start 未降级时 `type()==Camera`，构造阶段不触发外设枚举 |

## 四、过程中发现并修复的问题

| 问题 | 现象 | 根因 | 处理 |
|---|---|---|---|
| CMake 拷贝 DLL 的目标名笔误 | 工厂测试目标 `POST_BUILD` 拷贝命令误写成既有目标名 | 新增块复制模板时未同步替换目标名 | 改为 `test_tst_frame_source_factory` 自身的 `TARGET_FILE_DIR`，重新配置编译通过 |

## 五、覆盖边界（本批不计入测试结论）

- 摄像头真实取帧、打开失败 / 占用降级虚拟源、帧独立性：依赖本机外设，由 `manual/tst_camera_source.cpp` 与 `docs/camera_source_手工验证.md` 本机走查覆盖，默认 `OFF` 不进 CTest / CI；
- 工厂产出帧源与 `DeviceManager`、`Reporter` 采集循环的协作装配：后续 `main.cpp` 装配与 `TC-INT` 回环覆盖；
- `File` 视频文件源本期未实现，当前按虚拟源兜底，落地文件源后补充对应分支用例。

## 六、结论

`FrameSourceFactory` 本批约定的类型分发（Camera / Virtual）、未实现类型兜底、实例所有权返回全部验证通过；既有 shared / 帧源 / 设备表 / Reporter 协议用例无回归。测试可随一键脚本 `scripts/run_tests.ps1` 复跑。
