# 查看端：设备目录、宫格预览、回放时间轴、告警列表、配置面板
set(CMAKE_AUTOMOC ON)

# 网络接入层收发走 Network；Core 供事件循环 / 对象树。Widgets / Multimedia 留面板批次再补。
find_package(Qt6 REQUIRED COMPONENTS Core Network)

add_executable(monitor_client
    src/main.cpp
    src/clientsession.cpp
    src/clientprotocol.cpp
    include/client/clientsession.h
    include/client/clientprotocol.h
)

target_include_directories(monitor_client PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(monitor_client PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
)
