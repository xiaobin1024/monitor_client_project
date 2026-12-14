# monitor_shared：三端共用的纯标准库协议层（帧编解码 / CRC / 数据结构 / 序号）。
# 不依赖 Qt；平台服务链接后仍为纯标准库后台进程，服务器无需安装 Qt 运行时。
add_library(monitor_shared STATIC
    src/Crc16.cpp
    src/Codec.cpp
    src/FrameCodec.cpp
    src/Sequence.cpp
    src/PayloadCodec.cpp
)

target_include_directories(monitor_shared PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_compile_features(monitor_shared PUBLIC cxx_std_17)
