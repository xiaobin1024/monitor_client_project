# 平台服务：接入网关、设备目录、多路分发、录像索引、告警汇聚、配置下发
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Network Sql)

add_executable(platform_server
    src/main.cpp
    src/session.cpp
    src/gateway.cpp
    src/registry.cpp
    src/dispatcher.cpp
    src/recordstore.cpp
    src/alertcenter.cpp
    src/configcenter.cpp
    src/platform_assembly.cpp
    include/platform/session.h
    include/platform/gateway.h
    include/platform/registry.h
    include/platform/dispatcher.h
    include/platform/recordstore.h
    include/platform/alertcenter.h
    include/platform/configcenter.h
    include/platform/platform_assembly.h
)

target_include_directories(platform_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(platform_server PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Sql
)
