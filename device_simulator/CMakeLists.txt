# 采集端：多路帧源、设备身份、注册心跳、帧 / 片段 / 告警上报、指令应答
set(CMAKE_AUTOMOC ON)

# QImage / QPainter 走 Gui；摄像头枚举与取帧走 Multimedia；平台收发走 Network。
find_package(Qt6 REQUIRED COMPONENTS Core Gui Multimedia Network)

add_executable(device_simulator
    src/main.cpp
    src/virtual_source.cpp
    src/camera_source.cpp
    src/frame_source_factory.cpp
    src/device_manager.cpp
    src/reporter.cpp
    src/device_session.cpp
    include/device_simulator/iframe_source.h
    include/device_simulator/virtual_source.h
    include/device_simulator/camera_source.h
    include/device_simulator/frame_source_factory.h
    include/device_simulator/device_manager.h
    include/device_simulator/reporter.h
    include/device_simulator/device_session.h
)

target_include_directories(device_simulator PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(device_simulator PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Gui
    Qt6::Multimedia
    Qt6::Network
)

# 部署 Qt 运行时 DLL 与平台 / Multimedia 后端插件：缺后端插件则无可用后端，
# videoInputs 枚举不到摄像头（Release 口径；Debug 插件名待补）。
get_target_property(_qt6_gui_loc Qt6::Gui LOCATION)
get_filename_component(_qt6_bin_dir "${_qt6_gui_loc}" DIRECTORY)
get_filename_component(_qt6_prefix "${_qt6_bin_dir}" DIRECTORY)

add_custom_command(TARGET device_simulator POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:device_simulator>
            "$<TARGET_FILE_DIR:device_simulator>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_custom_command(TARGET device_simulator POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:device_simulator>/platforms"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_qt6_prefix}/plugins/platforms/qwindows.dll"
            "$<TARGET_FILE_DIR:device_simulator>/platforms/"
    VERBATIM)

add_custom_command(TARGET device_simulator POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:device_simulator>/multimedia"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_qt6_prefix}/plugins/multimedia/windowsmediaplugin.dll"
            "$<TARGET_FILE_DIR:device_simulator>/multimedia/"
    VERBATIM)

# JPEG 编码插件：采集循环 QImageWriter 写 JPEG 依赖 imageformats/qjpeg.dll。
add_custom_command(TARGET device_simulator POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:device_simulator>/imageformats"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_qt6_prefix}/plugins/imageformats/qjpeg.dll"
            "$<TARGET_FILE_DIR:device_simulator>/imageformats/"
    VERBATIM)
