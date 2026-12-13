# 采集端：多路帧源、设备身份、注册心跳、帧 / 片段 / 告警上报、指令应答
set(CMAKE_AUTOMOC ON)

# 本轮骨架用到 QImage / QPainter（Qt6::Gui）；摄像头源接入时再追加 Qt6::Multimedia。
find_package(Qt6 REQUIRED COMPONENTS Core Gui)

add_executable(device_simulator
    src/main.cpp
    src/virtual_source.cpp
    include/device_simulator/iframe_source.h
    include/device_simulator/virtual_source.h
)

target_include_directories(device_simulator PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(device_simulator PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Gui
)
