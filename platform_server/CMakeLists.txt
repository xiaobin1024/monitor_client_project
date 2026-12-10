# 平台服务：接入网关、设备目录、多路分发、录像索引、告警汇聚、配置下发
add_executable(platform_server
    src/main.cpp
)

target_include_directories(platform_server PRIVATE
    ${CMAKE_SOURCE_DIR}/shared
)

# 后续模块开发按需链接：Qt6::Network Qt6::Sql Threads::Threads
