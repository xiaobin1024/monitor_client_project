# 采集端：多路帧源、设备身份、注册心跳、帧 / 片段 / 告警上报、指令应答
add_executable(device_simulator
    src/main.cpp
)

target_include_directories(device_simulator PRIVATE
    ${CMAKE_SOURCE_DIR}/shared
)

# 后续模块开发按需链接：Qt6::Network Qt6::Multimedia
