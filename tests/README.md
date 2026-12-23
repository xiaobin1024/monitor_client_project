# 测试套件说明

> 总测试设计（分层、环境、阶段对应、CI 流水线、服务器规格）见 `docs/测试计划.md`；
> 本文件只作为 `tests/` 目录的入口索引：有哪些用例、覆盖什么、如何运行、当前边界。

## 一、目录分层

| 目录 | 层级前缀 | 覆盖对象 | 现状 |
|---|---|---|---|
| `unit/` | `TC-UT` | 不依赖网络 / UI 的纯逻辑（CRC、编解码游标、序号） | 已落地 |
| `protocol/` | `TC-PROTO` | 帧字节层：成帧拆包、粘包半包、校验丢弃、命令码 | 已落地 |
| `integration/` | `TC-INT` | 单进程内模块协作，对端 mock / 桩 socket | Reporter 回环、DeviceSession 装配闭环已落地，其余随业务模块补 |
| `e2e/` | `TC-E2E` | 本机三进程主流程闭环 | 占位，全链路贯通后补 |
| `manual/` | `TC-EX` / `TC-THREAD` | 外设相关本机手工测试，开关默认 `OFF`，不注册 CTest、不进 CI | 摄像头源 |

## 二、当前用例清单

| 测试文件 | 层级 | 覆盖点 |
|---|---|---|
| `unit/tst_crc16.cpp` | TC-UT | CRC-16/CCITT-FALSE 已知向量 `0x29B1`；空输入返回初值；同输入确定性；篡改一字节 CRC 变化 |
| `unit/tst_codec.cpp` | TC-UT | u8/u16/u32/u64 大端往返；大端字节序；ASCII / 中文 UTF-8 字符串往返；字节段往返；越界读取返回 false 不抛异常 |
| `unit/tst_sequence.cpp` | TC-UT | 序号从 1 起、连续递增、跳过保留值 0、`reset` 重计、实例间互不影响 |
| `unit/tst_virtual_source.cpp` | TC-UT | 虚拟帧源：尺寸格式、源类型、就绪态翻转、序号自增、通道配色取模、帧独立副本、运行时改色（离屏 Qt Gui） |
| `unit/tst_device_manager.cpp` | TC-UT | 设备表增删改查、心跳刷新、告警标志置清、目录拷贝与顺序、不存在条目空操作安全 |
| `unit/tst_frame_source_factory.cpp` | TC-UT | 帧源工厂类型分发：Virtual 造虚拟源可取帧、未实现 File 回退虚拟源、Camera 造摄像头源实例（构造层不枚举外设） |
| `protocol/tst_frame_codec.cpp` | TC-PROTO | 编解码往返字段与载荷一致；粘包两帧连取；半包分段等待；篡改载荷丢弃计数；前导残字节魔数定位；空载荷；版本不符丢弃；超长载荷长度保留缓冲不崩溃 |
| `protocol/tst_command_code.cpp` | TC-PROTO | 18 个命令码数值与契约一致；段内编号不重复 |
| `protocol/tst_payload_codec.cpp` | TC-PROTO | Device/Record/Alert/Config 与心跳/帧/ACK/注册应答/回放查询/回放分片载荷往返；截断解析安全；帧长越限保护 |
| `integration/tst_reporter.cpp` | TC-INT | 本地 QTcpServer 桩回环：连接建立、注册成功/拒绝往返、帧头与载荷校验、周期心跳、断线半包复位重连、帧/片段/告警上行组帧与未注册门禁、CmdPush 解析分发与 CmdAck 应答、告警 ACK 配对出队与断连缓存补发 |
| `integration/tst_device_session.cpp` | TC-INT | 装配闭环：注册成功进入采集态、采集上行帧可被收到并反解、断连停采、注册拒绝不上行；桩为本地 QTcpServer 回环 |

### 手工验证（不注册 CTest）

| 文件 / 文档 | 层级 | 覆盖点 |
|---|---|---|
| `manual/tst_camera_source.cpp` | TC-EX / TC-THREAD | 摄像头源初始态、枚举只读、真实取帧、未启动生命周期安全、无设备 / 占用降级、帧独立性；`BUILD_CAMERA_TESTS=ON` 才编译，不 `add_test`，环境不满足 `GTEST_SKIP` |
| `docs/camera_source_手工验证.md` | TC-EX / TC-THREAD | 摄像头枚举、取帧、打开 / 中途出错 / 占用不可用自动降级虚拟源、停止释放、帧独立性；依赖本机外设，以本机手工走查为准 |
| `docs/camera_source_测试报告.md` | TC-EX / TC-THREAD | 本机实跑结果汇总（通过 / 跳过 / 失败）、逐条用例、缺后端插件根因与覆盖边界 |

## 三、如何运行

### 一键脚本（推荐）

在工程根目录执行：

```powershell
# 全量 Release
powershell -ExecutionPolicy Bypass -File scripts/run_tests.ps1

# Debug 构建
powershell -ExecutionPolicy Bypass -File scripts/run_tests.ps1 -Config Debug

# 只跑用例名匹配正则的用例（透传 ctest -R）
powershell -ExecutionPolicy Bypass -File scripts/run_tests.ps1 -Filter codec
```

脚本依次完成：CMake 配置（`-DBUILD_TESTING=ON`）→ 编译 → CTest 运行；任一步失败即中止并返回非零退出码。

### 手动命令

```powershell
# 配置（首次或改动 CMake 后）
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON `
  -DCMAKE_TOOLCHAIN_FILE=D:/Projects/gettest/vcpkg/scripts/buildsystems/vcpkg.cmake

# 编译
cmake --build build --config Release

# 跑全部
ctest --test-dir build -C Release --output-on-failure

# 只跑某一类
ctest --test-dir build -C Release -R unit --output-on-failure
```

测试可执行文件位于 `build/bin/tests/<Config>/`，gtest 运行时 DLL 已由 CMake 拷贝到同目录，可直接双击运行。

## 四、覆盖边界（本期不计入测试结论）

- 业务结构体（`Device/Record/Alert/Config`）↔ 载荷字节转换已落地，见 `docs/payload_codec_用例.md` 与 `docs/payload_codec_测试报告.md`；Reporter 连接 / 注册 / 心跳 / 断线复位 / 帧-片段-告警上行 / CmdPush 分发与 ACK / 告警配对补发回环已覆盖，见 `docs/reporter_用例.md` 与 `docs/reporter_测试报告.md`；告警 ACK 超时重传、指令类型枚举细化与自动重连时序待后续批次补；DeviceSession 装配闭环（注册联动采集、上行帧反解、断连停采、拒绝不上行）已覆盖，见 `docs/device_session_用例.md` 与 `docs/device_session_测试报告.md`；
- 采集端 / 平台 / 客户端业务模块、mock socket、三进程联合、多线程与异常稳定性用例，随对应阶段开发补充；
- `CameraSource` 摄像头骨架已编译通过；真实取帧与降级路径依赖本机外设，测试源码在 `manual/`，由 `BUILD_CAMERA_TESTS`（默认 `OFF`）控制编译，不注册 CTest、不进 CI，按 `docs/camera_source_手工验证.md` 本机走查；CMake `POST_BUILD` 自动部署 windows 平台插件与 Multimedia 后端插件（`windowsmediaplugin.dll`），缺后端插件会枚举为空且不弹权限框；
- 跨网（阶段 2）、多设备（阶段 3）场景按 `docs/测试计划.md` 以手工记录为主，不纳入 CI。

## 五、新增用例约定

1. 在对应层级目录新建 `<tst_xxx>.cpp`，使用 `TEST(套件, 用例)` + `EXPECT/ASSERT` 断言；
2. 在 `tests/CMakeLists.txt` 的 `TEST_TARGETS` 清单登记相对路径；
3. 测试直接链接 `monitor_shared` 真实代码，不复制被测逻辑；
4. 未实现的功能不写"假通过"用例，覆盖范围以本文件与 `docs/测试计划.md` 为准。
