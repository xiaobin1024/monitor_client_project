# 查看端：设备目录、宫格预览、回放时间轴、告警列表、配置面板
add_executable(monitor_client
    src/main.cpp
)

target_link_libraries(monitor_client PRIVATE monitor_shared)

# 后续模块开发按需链接：Qt6::Widgets Qt6::Network Qt6::Multimedia
