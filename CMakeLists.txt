cmake_minimum_required(VERSION 3.16)
project(monitor_client_project VERSION 0.1.0 LANGUAGES CXX)

# ----------------------------------------------------------------------------
# 多路网络视频监控客户端（三进程集中式平台）
#   device_simulator  采集端（多路帧源 / 注册心跳 / 上报）
#   platform_server   平台服务（接入 / 目录 / 分发 / 录像 / 告警 / 配置）
#   monitor_client    查看端（目录 / 宫格预览 / 回放 / 告警 / 配置）
# 公共协议与数据结构见 shared/ 与 docs/。
# ----------------------------------------------------------------------------

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# MSVC 下统一 UTF-8 源码与执行字符集，避免中文字符串被按 GBK 误读乱码
if(MSVC)
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/utf-8>")
    add_definitions(-DUNICODE -D_UNICODE)
endif()

# 构建类型（Debug / Release）说明：
# - 多配置生成器（Visual Studio）：CMAKE_BUILD_TYPE 不生效，实际类型由编译期
#   `cmake --build <dir> --config Release|Debug` 决定，一套工程文件可出多种。
# - 单配置生成器（Ninja / Makefile）：配置期由 CMAKE_BUILD_TYPE 固定，一次只出一种。
# 下面的默认 Release 仅对单配置生成器兜底；CI 与本机按需显式传
# -DCMAKE_BUILD_TYPE=...（单配置）或 --config ...（多配置）。
# 注意 CRT 匹配：Debug 用 /MDd 配 Qt Debug 库，Release 用 /MD 配 Qt Release 库，不混用。
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Qt 6.6.3（msvc2019_64）前缀路径；骨架阶段不链接 Qt，后续模块开发按需 find_package。
# 若本机 Qt 安装位置不同，可通过 -DCMAKE_PREFIX_PATH=... 覆盖。
if(NOT CMAKE_PREFIX_PATH)
    set(CMAKE_PREFIX_PATH "D:/qt/6.6.3/msvc2019_64" CACHE PATH "Qt prefix path" FORCE)
endif()

# 构建产物统一输出到 build/bin
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# 单元测试开关：默认关闭，CI 或本地调试时传 -DBUILD_TESTING=ON 打开
option(BUILD_TESTING "Build unit tests" OFF)

add_subdirectory(shared)
add_subdirectory(device_simulator)
add_subdirectory(platform_server)
add_subdirectory(monitor_client)

if(BUILD_TESTING)
    enable_testing()
    add_subdirectory(tests)
endif()
