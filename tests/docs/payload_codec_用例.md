# PayloadCodec 协议测试用例设计（TC-PROTO）

> 被测对象：`shared` 的结构体 ↔ 载荷字节转换（`shared/include/monitor/PayloadCodec.h`）
> 接口契约：`shared/跨端契约说明.md` 第四章 Device / Record / Alert / Config 排布；第三章心跳、帧、ACK、注册应答载荷
> 层级前缀：`TC-PROTO`（协议层字节往返，纯标准库，不启网络、不依赖 Qt）
> 执行方式：随 `ctest` 运行，目标 `test_tst_payload_codec`，用例文件 `tests/protocol/tst_payload_codec.cpp`

## 一、被测行为摘要

`PayloadCodec` 在现有 `Writer / Reader`（大端标量 + 长度前缀 UTF-8 字符串）之上，把四个公共结构体与心跳 / 帧 / ACK / 注册应答载荷在内存对象与字节序列之间互相转换。字段顺序严格按契约第四章排布；解析侧任一字段越界读取即返回 `false`，不抛异常。

| 转换对象 | 序列化 | 解析 | 契约依据 |
|---|---|---|---|
| `Device` | `serializeDevice` | `parseDevice` | 4.1 |
| `Record` | `serializeRecord` | `parseRecord` | 4.2 |
| `Alert` | `serializeAlert` | `parseAlert` | 4.3 |
| `Config` | `serializeConfig` | `parseConfig` | 4.4 |
| 心跳 body | `serializeHeartbeat` | `parseHeartbeat` | 3.2 / 六 |
| 帧 body | `serializeFramePayload` | `parseFramePayload` | 3.2 / 六 |
| 指令 ACK | `serializeAck` | `parseAck` | 3.2 |
| 注册应答 | `serializeRegisterAck` | `parseRegisterAck` | 3.2 |

## 二、用例清单

| 用例编号 | 标题 | 前置条件 | 操作步骤 | 预期结果 |
|---|---|---|---|---|
| TC-PROTO-PC-001 | Device 全字段往返一致 | 构造填满各字段的 `Device`（含中英文 UTF-8 名称、三类字符串、枚举与边界值） | `serializeDevice` 得字节流，构造 `Reader` 后 `parseDevice` 回新对象 | 逐字段相等：`deviceId/name/location/ip/channel/status/fps/sourceType/lastHeartbeat/alarmFlag` 全部一致 |
| TC-PROTO-PC-002 | Record 往返一致 | 构造填满字段的 `Record`（含 `filePath` 中文路径、`frameCount`） | 序列化 → 解析回新对象 | 七字段逐字段相等 |
| TC-PROTO-PC-003 | Alert 往返一致（枚举回读） | 构造 `Alert`，`type=Detect`、`level=High`、`status=Acked`，含描述消息 | 序列化 → 解析回新对象 | 标量、时间戳、字符串一致，三个枚举按原值回读 |
| TC-PROTO-PC-004 | Config 往返一致 | 构造 `Config`（通道名、帧率、阈值、采集开关） | 序列化 → 解析回新对象 | 六字段逐字段相等 |
| TC-PROTO-PC-005 | 心跳载荷往返一致 | 取一个填好 `status/fps/alarmFlag/lastHeartbeat` 的 `Device` | `serializeHeartbeat` → `parseHeartbeat` 回新对象 | 状态、帧率、告警标志、时间戳一致；`deviceId` 不进心跳 body（由帧头携带） |
| TC-PROTO-PC-006 | 帧载荷往返一致（含空字节段） | ① 构造一段非空 MJPEG 字节；② 再构造空字节段 | 两种分别 `serializeFramePayload` → `parseFramePayload` | 时间戳、帧序号、字节段长度与内容一致；空段解析后字节向量为空 |
| TC-PROTO-PC-007 | ACK 载荷往返 | ① 非空 `message`；② 空 `message`；结果码取 `Ok` 与 `BadParam` | `serializeAck` → `parseAck` | 结果码一致，消息串一致（空串回读为空） |
| TC-PROTO-PC-008 | 注册应答往返 | 构造 `deviceId=1001`、结果码 `Ok` | `serializeRegisterAck` → `parseRegisterAck` | deviceId 与结果码一致 |
| TC-PROTO-PC-009 | 截断载荷解析失败不崩溃 | 取 `Device` 完整字节流，去掉末尾 1～2 字节 | 对截断后的 `Reader` 调 `parseDevice` | 返回 `false`，不抛异常、不写越界；其余已读字段不要求有效 |
| TC-PROTO-PC-010 | 帧长超出 uint16 上限返回空 | 构造长度大于 `65535` 的数据指针（长度参数越限） | 调 `serializeFramePayload` | 返回空字节向量，不截断、不写入超长长度前缀 |

## 三、字段基准（与 `MessageTypes.h` 一致）

- `Device`：`deviceId(u32) → name(str) → location(str) → ip(str) → channel(u8) → status(u8) → fps(u16) → sourceType(u8) → lastHeartbeat(u64) → alarmFlag(u8)`。
- 枚举落字节为 `uint8`：`DeviceStatus / SourceType / AlertType / AlertLevel / AlertStatus`；解析侧按原值 `static_cast` 回枚举。
- 字符串一律 `uint16` 长度前缀 + UTF-8 字节，无 `\0` 结尾。

## 四、覆盖边界（本批不计入测试结论）

- 帧头拼装、CRC 校验、半包 / 粘包 / 篡改丢弃：由 `tst_frame_codec.cpp` 覆盖，本批不重复；
- 网络收发、注册 / 心跳 / 上报的真实链路：后续 Reporter 集成测试以 mock 平台回环覆盖；
- 枚举取值范围合法性校验：本层只做字节回读，不拒绝未知枚举值（范围收敛在业务层判断）；
- 字符串长度前缀超过 `uint16` 上限的截断行为：由 `Writer / Reader` 单元用例覆盖。
