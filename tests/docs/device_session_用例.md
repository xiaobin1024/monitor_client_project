# DeviceSession 集成测试用例设计（TC-INT）

> 被测对象：`device_simulator` 的 `DeviceSession`（`device_simulator/include/device_simulator/device_session.h`）
> 接口契约：`docs/类与接口设计.md` 1.5 `Reporter` 装配闭环；帧源 / 设备表见 1.1~1.4
> 层级前缀：`TC-INT`（进程内本地回环，对端用 `QTcpServer` 桩隔离，不连真实平台、不弹界面、不依赖摄像头外设）
> 执行方式：随 `ctest` 运行，目标 `test_tst_device_session`，用例文件 `tests/integration/tst_device_session.cpp`

## 一、被测行为摘要

`DeviceSession` 是一路设备的装配体：工厂造帧源 → 登记本地设备表 → `Reporter` 连接注册 → 注册成功后由采集定时器取帧、编码 JPEG 并上行。本批验证装配链路的状态联动与上行闭环，不重复覆盖 Reporter 内部组帧 / 拆包 / 应答配对（已由 `TC-INT-RP` 覆盖）。

测试在进程内起一个 `QTcpServer` 桩（监听 `127.0.0.1:0`，系统分配端口），桩侧用 `FrameReassembler` 拆包缓存完整帧，按用例回注册应答；`DeviceSession` 与桩经回环 socket 通信。

| 行为 | 被测要点 |
|---|---|
| 装配身份一致 | 工厂按设备源类型造帧源；本地设备表登记的设备与上报身份一致 |
| 注册成功联动 | 桩回 `RegisterAck(Ok)` 后触发 `online`，采集定时器启动，`isStreaming()==true` |
| 采集上行闭环 | 上线后定时器取帧 → JPEG 编码 → `sendFrame`；桩侧收到 `FrameReport`，载荷 `ts/frameSeq` 可解析、JPEG 字节可反解为 `QImage` |
| 断连停采 | 桩断开连接后触发 `offline`，采集定时器停止，窗口内不再收到新帧 |
| 注册拒绝不上行 | 桩回失败结果码，触发 `registerFailed`，`isStreaming()==false`，窗口内无上行帧 |

## 二、用例清单

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-INT-DS-001 | 注册成功进入采集态 | 桩已监听；构造 `DeviceSession`（Virtual 源） | ① `session.start()`；② 等待桩侧收到注册帧；③ 桩回 `RegisterAck(Ok)`；④ 等待 `online` 信号 | `online` 触发一次；`isStreaming()==true`；帧源已启动 |
| TC-INT-DS-002 | 采集上行帧可被收到并反解 | 已按 DS-001 完成注册上线 | ① 等待桩侧取到 `FrameReport` 帧；② 解析帧载荷 `ts / frameSeq / JPEG`；③ 用 `QImageReader` 反解 JPEG 字节 | 帧头 `deviceId/channel` 与配置一致；载荷 `frameSeq` 从 1 递增；JPEG 非空且可反解为 320×240 `QImage` |
| TC-INT-DS-003 | 断连后停止采集 | 已上线采集中 | ① 桩关闭对端连接；② 等待 `offline` 信号；③ 等待一个采集周期后再取桩侧缓存 | `offline` 触发；`isStreaming()==false`；窗口内桩侧不再收到新的 `FrameReport` |
| TC-INT-DS-004 | 注册被拒不上行 | 桩已监听；`Reporter` 自动重连已关闭 | ① `session.start()`；② 桩收到注册帧后回 `RegisterAck(BadParam)`；③ 等待 `registerFailed`；④ 短窗口内取桩侧缓存 | `registerFailed` 带回失败结果码；`isStreaming()==false`；窗口内桩侧无 `FrameReport` |

## 三、覆盖边界（本批不计入测试结论）

- 帧源内部取帧节奏、帧独立性、摄像头真实取帧与降级：分别由 `TC-UT` 虚拟源用例与 `manual` 摄像头走查覆盖；
- Reporter 组帧 / 拆包 / CRC / 心跳 / 告警配对补发：由 `TC-INT-RP` 回环用例覆盖；
- 多路并发采集、配置 / 指令生效、片段落盘与回放：随后续阶段补；
- 三进程真实闭环（采集端 ↔ platform_server ↔ monitor_client）：留 `TC-E2E`，平台进程落地后补。
