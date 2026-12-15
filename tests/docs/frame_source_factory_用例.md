# FrameSourceFactory 单元测试用例设计（TC-UT）

> 被测对象：`device_simulator` 的 `FrameSourceFactory`（`device_simulator/include/device_simulator/frame_source_factory.h`）
> 接口契约：`docs/类与接口设计.md` 1.3.1 `FrameSourceFactory`；帧源接口见 1.1 `IFrameSource`，源类型枚举见 `shared` 契约 0.2
> 层级前缀：`TC-UT`（纯逻辑单元测试，不启网络、不弹界面；Camera 分支只在构造层校验类型，不触发外设枚举）
> 执行方式：随 `ctest` 运行，目标 `test_tst_frame_source_factory`，用例文件 `tests/unit/tst_frame_source_factory.cpp`

## 一、被测行为摘要

`FrameSourceFactory` 是装配层的轻量静态工厂：按 `SourceConfig.type` 选择具体帧源子类，返回 `std::unique_ptr<IFrameSource>`。上层只依赖 `IFrameSource` 接口，工厂是装配层唯一感知 `CameraSource / VirtualSource` 具体子类的位置。外设可用性由 `CameraSource` 内部降级兜底，工厂不预判外设是否存在。

| 配置类型 | 工厂产出 | 被测要点 |
|---|---|---|
| `Virtual` | `VirtualSource` | 源类型为虚拟源，可启动取帧 |
| `File`（本期未实现） | 回退 `VirtualSource` | 未实现源类型按虚拟源兜底，不返回空 |
| `Camera` | `CameraSource` | 构造摄像头源实例；构造阶段不枚举外设，类型层可校验 |

## 二、用例清单

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-UT-FSF-001 | Virtual 配置造出虚拟源 | 工厂无状态 | ① `SourceConfig.type=Virtual`，填 deviceId/channel/fps；② `createSource`；③ `start()` 后取一帧 | 返回非空；`type()==Virtual`；启动后 `nextFrame()` 返回非空 `QImage` |
| TC-UT-FSF-002 | 未实现 File 类型回退虚拟源 | 工厂无状态 | `SourceConfig.type=File` 后 `createSource` | 返回非空；`type()==Virtual`，不返回空指针、不抛异常 |
| TC-UT-FSF-003 | Camera 配置造出摄像头源实例 | 工厂无状态，离屏环境 | `SourceConfig.type=Camera` 后 `createSource`，不调用 `start()` | 返回非空；未降级状态下 `type()==Camera`；构造阶段不触发摄像头枚举 / 打开 |

## 三、覆盖边界（本批不计入测试结论）

- 摄像头真实取帧、打开失败 / 占用降级虚拟源、帧独立性：依赖本机外设，由 `manual/tst_camera_source.cpp` 与 `docs/camera_source_手工验证.md` 本机走查覆盖，默认 `OFF` 不进 CTest / CI；
- 工厂产出帧源与 `DeviceManager`、`Reporter` 采集循环的协作装配：后续 `main.cpp` 装配与 `TC-INT` 回环覆盖；
- `File` 视频文件源本期未实现，当前按虚拟源兜底，落地文件源后补充对应分支用例。
