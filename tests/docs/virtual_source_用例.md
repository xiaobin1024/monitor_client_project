# VirtualSource 单元测试用例设计（TC-UT）

> 被测对象：`device_simulator` 的 `VirtualSource`（`device_simulator/include/device_simulator/virtual_source.h`）
> 接口契约：`docs/类与接口设计.md` 1.2 `VirtualSource`；帧源抽象见同节 1.1 `IFrameSource`
> 层级前缀：`TC-UT`（纯逻辑单元测试，不启网络、不弹界面、不依赖摄像头外设）
> 执行方式：随 `ctest` 运行，目标 `test_tst_virtual_source`，用例文件 `tests/unit/tst_virtual_source.cpp`

## 一、被测行为摘要

`VirtualSource` 是纯内存程序化帧源：按构造绑定的 `deviceId / channel / fps` 生成 `320×240`、`Format_RGB888` 的 `QImage`，画面携带设备号、通道号、帧序号与时间戳；每路按通道号从固定配色板循环取色。

| 方法 | 被测行为 |
|---|---|
| `start()` | 置运行态、帧序号归零，返回 `true`（纯内存源恒可用） |
| `stop()` | 置非运行态 |
| `nextFrame()` | 生成下一帧独立 `QImage`，帧序号自增 |
| `type()` | 固定返回 `SourceType::Virtual` |
| `isReady()` | 反映运行态 |
| `setChannelColor()` | 运行时改通道号与配色 |
| `setFps()` | 保存标称帧率（节流节奏后续接入采集线程时实现，本批不测行为） |

## 二、用例清单

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-UT-VS-001 | 帧尺寸与像素格式 | 构造 `deviceId=1001, channel=0, fps=10` 并 `start()` | 调用一次 `nextFrame()`，读取 `width()/height()/format()` | 宽 `320`、高 `240`，格式 `QImage::Format_RGB888`，图像非空 |
| TC-UT-VS-002 | 源类型固定为虚拟源 | 同上 | 调用 `type()` | 返回 `monitor::SourceType::Virtual` |
| TC-UT-VS-003 | 就绪状态随 start/stop 翻转 | 构造后未启动 | ① 读 `isReady()`；② `start()` 后再读；③ `stop()` 后再读 | 启动前 `false`；启动后 `true`；停止后 `false` |
| TC-UT-VS-004 | 帧序号自增 | `start()` 后帧序号为 0 | 连续调用两次 `nextFrame()`，分别读 `frameIndex()` | 首次取帧后序号为 `1`，第二次为 `2`，严格递增 |
| TC-UT-VS-005 | 通道配色按色板取模 | 分别构造 `channel=0 / 1 / 5` | 各 `start()` 后取一帧，读左上角 `(2,2)` 底色像素 | 通道 0 = 绿 `RGB(46,125,50)`；通道 1 = 蓝 `RGB(21,101,192)`；通道 5 取模 `5%4=1`，与通道 1 同为蓝 |
| TC-UT-VS-006 | 返回帧为独立副本 | `start()` | ① 取帧 A；② 再取帧 B；③ 将 A 整体填红；④ 读 B 左上角底色 | B 底色不受 A 改写影响，两帧缓冲不共享同一可写数据 |
| TC-UT-VS-007 | setChannelColor 运行时改色 | 构造 `channel=0`，`start()` 取一帧记底色 | 调用 `setChannelColor(2, 橙色 RGB(230,92,0))` 后再取一帧 | 新帧底色为橙色，通道号同步更新为 2 |

## 三、色板基准（与 `virtual_source.cpp` 匿名命名空间一致）

| 通道取模 | 颜色 | RGB |
|---|---|---|
| 0 | 绿 | `(46, 125, 50)` |
| 1 | 蓝 | `(21, 101, 192)` |
| 2 | 橙 | `(230, 92, 0)` |
| 3 | 紫 | `(106, 27, 154)` |

## 四、覆盖边界（本批不计入测试结论）

- 帧率节流 / 定时取帧节奏：`m_fps` 暂存，采集线程与定时器接入后再补；
- 摄像头源 `CameraSource`：枚举、打开、线程读帧、降级虚拟源，属后续模块用例；
- 帧内文字（设备号 / 时间戳）的像素级内容校验：本批只校验尺寸、底色、序号与独立性，不逐像素比对文字；
- 多线程并发取帧：随线程模型落地后补 `TC-THREAD` 用例。
