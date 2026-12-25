# ============================================================================
# 测试套件（GoogleTest + CTest）
#
# 仅在顶层 -DBUILD_TESTING=ON 时由 add_subdirectory(tests) 引入。
# 组织方式：
#   - 每个测试源文件编译为独立可执行文件，避免一个文件符号冲突拖垮全部用例；
#   - 链接主工程静态库 monitor_shared，直接覆盖真实代码，不复制被测逻辑；
#   - 通过 add_test() 注册到 CTest，ctest --output-on-failure 一次跑完；
#   - gtest/gmock 为动态库，POST_BUILD 把运行时 DLL 拷到 exe 目录，
#     保证 ctest 子进程与手动双击均可运行（CTest 不继承 IDE 的 PATH）。
# ============================================================================

# ---------- 定位 GTest CONFIG 包 ----------
# 配了 vcpkg 工具链（CMAKE_TOOLCHAIN_FILE）时前缀路径自动可见；
# 这里再按 VCPKG_ROOT / 本机已知路径兜底设置 GTest_DIR，保证本地可直接配置。
if(NOT GTest_DIR)
    if(DEFINED ENV{VCPKG_ROOT})
        set(_vcpkg_root "$ENV{VCPKG_ROOT}")
    elseif(EXISTS "D:/Projects/gettest/vcpkg/scripts/buildsystems/vcpkg.cmake")
        set(_vcpkg_root "D:/Projects/gettest/vcpkg")
    endif()
    if(_vcpkg_root)
        set(GTest_DIR "${_vcpkg_root}/installed/x64-windows/share/gtest"
            CACHE PATH "GTest CONFIG package dir")
    endif()
endif()

find_package(GTest CONFIG REQUIRED)

# 采集端帧源测试依赖 Qt6::Gui（QImage / QPainter / QColor）；Reporter 回环依赖 Network/Test。
find_package(Qt6 REQUIRED COMPONENTS Gui Multimedia Network Sql Test)

# 测试产物统一输出目录
set(TEST_OUTPUT_DIR "${CMAKE_BINARY_DIR}/bin/tests")

# ---------- 测试用例清单（相对 tests/ 目录，不含 .cpp） ----------
# 后续新增用例：在对应目录放 .cpp 后，把相对路径加到这里即可。
set(TEST_TARGETS
    unit/tst_crc16
    unit/tst_codec
    unit/tst_sequence
    protocol/tst_frame_codec
    protocol/tst_command_code
    protocol/tst_payload_codec
)

foreach(rel ${TEST_TARGETS})
    set(test_src "${CMAKE_CURRENT_SOURCE_DIR}/${rel}.cpp")
    get_filename_component(test_name "${rel}" NAME)
    set(test_target "test_${test_name}")

    if(NOT EXISTS "${test_src}")
        message(WARNING "跳过不存在的测试文件: ${rel}.cpp")
        continue()
    endif()

    add_executable(${test_target} "${test_src}")
    target_link_libraries(${test_target} PRIVATE
        monitor_shared
        GTest::gtest
        GTest::gtest_main
    )
    # gmock 仅在被引用时再链接，避免无用依赖（本批用例暂未使用）。

    set_target_properties(${test_target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    )

    # 部署 gtest/gmock 运行时 DLL（按当前构建类型自动取 Release/Debug）。
    add_custom_command(TARGET ${test_target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_RUNTIME_DLLS:${test_target}>
                "$<TARGET_FILE_DIR:${test_target}>"
        COMMAND_EXPAND_LISTS
        VERBATIM)

    add_test(NAME "${rel}"
             COMMAND ${test_target}
             WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
    set_tests_properties("${rel}" PROPERTIES TIMEOUT 60)
endforeach()

message(STATUS "已注册 ${TEST_TARGETS} 个测试目标（缺失文件已跳过）")

# ---------- 采集端帧源测试（依赖 Qt6::Gui，需编入被测源码） ----------
# 与上面纯标准库用例分开：被测源码 virtual_source.cpp 直接编入本目标，
# 不复制被测逻辑；头文件经 device_simulator/include 引入。
add_executable(test_tst_virtual_source
    "${CMAKE_CURRENT_SOURCE_DIR}/unit/tst_virtual_source.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/virtual_source.cpp"
)

target_include_directories(test_tst_virtual_source PRIVATE
    "${CMAKE_SOURCE_DIR}/device_simulator/include"
)

target_link_libraries(test_tst_virtual_source PRIVATE
    monitor_shared
    Qt6::Gui
    GTest::gtest
)

set_target_properties(test_tst_virtual_source PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
)

# 定位 Qt 安装前缀，部署离屏平台插件到测试 exe 目录（offscreen 平台，不弹窗）。
# Debug 插件名为 qoffscreend.dll，接入 Debug 构建时按需补充。
get_target_property(_qt6_gui_loc Qt6::Gui LOCATION)
get_filename_component(_qt6_bin_dir "${_qt6_gui_loc}" DIRECTORY)
get_filename_component(_qt6_prefix "${_qt6_bin_dir}" DIRECTORY)

add_custom_command(TARGET test_tst_virtual_source POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_virtual_source>
            "$<TARGET_FILE_DIR:test_tst_virtual_source>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_custom_command(TARGET test_tst_virtual_source POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:test_tst_virtual_source>/platforms"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_qt6_prefix}/plugins/platforms/qoffscreen.dll"
            "$<TARGET_FILE_DIR:test_tst_virtual_source>/platforms/"
    VERBATIM)

add_test(NAME "unit/tst_virtual_source"
         COMMAND test_tst_virtual_source
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("unit/tst_virtual_source" PROPERTIES TIMEOUT 60)

# ---------- DeviceManager 设备表（依赖 Qt6::Core 互斥锁，编入被测源码） ----------
add_executable(test_tst_device_manager
    "${CMAKE_CURRENT_SOURCE_DIR}/unit/tst_device_manager.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/device_manager.cpp"
)

target_include_directories(test_tst_device_manager PRIVATE
    "${CMAKE_SOURCE_DIR}/device_simulator/include"
)

target_link_libraries(test_tst_device_manager PRIVATE
    monitor_shared
    Qt6::Core
    GTest::gtest
    GTest::gtest_main
)

set_target_properties(test_tst_device_manager PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
)

add_custom_command(TARGET test_tst_device_manager POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_device_manager>
            "$<TARGET_FILE_DIR:test_tst_device_manager>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_test(NAME "unit/tst_device_manager"
         COMMAND test_tst_device_manager
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("unit/tst_device_manager" PROPERTIES TIMEOUT 60)

# ---------- 帧源工厂单元测试（依赖 Qt6::Gui/Multimedia，编入被测源码） ----------
add_executable(test_tst_frame_source_factory
    "${CMAKE_CURRENT_SOURCE_DIR}/unit/tst_frame_source_factory.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/frame_source_factory.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/virtual_source.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/camera_source.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/include/device_simulator/camera_source.h"
)

target_include_directories(test_tst_frame_source_factory PRIVATE
    "${CMAKE_SOURCE_DIR}/device_simulator/include"
)

target_link_libraries(test_tst_frame_source_factory PRIVATE
    monitor_shared
    Qt6::Gui
    Qt6::Multimedia
    GTest::gtest
)

set_target_properties(test_tst_frame_source_factory PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_frame_source_factory POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_frame_source_factory>
            "$<TARGET_FILE_DIR:test_tst_frame_source_factory>"
            COMMAND_EXPAND_LISTS
            VERBATIM)

add_custom_command(TARGET test_tst_frame_source_factory POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:test_tst_frame_source_factory>/platforms"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_qt6_prefix}/plugins/platforms/qoffscreen.dll"
            "$<TARGET_FILE_DIR:test_tst_frame_source_factory>/platforms/"
            VERBATIM)

add_test(NAME "unit/tst_frame_source_factory"
         COMMAND test_tst_frame_source_factory
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("unit/tst_frame_source_factory" PROPERTIES TIMEOUT 60)

# ---------- Reporter 回环集成测试（依赖 Qt6::Core/Network，编入被测源码） ----------
# 本地 QTcpServer 桩隔离对端；自带 QCoreApplication/main，不链 gtest_main。
add_executable(test_tst_reporter
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_reporter.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/reporter.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/include/device_simulator/reporter.h"
)

target_include_directories(test_tst_reporter PRIVATE
    "${CMAKE_SOURCE_DIR}/device_simulator/include"
)

target_link_libraries(test_tst_reporter PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_reporter PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_reporter POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_reporter>
            "$<TARGET_FILE_DIR:test_tst_reporter>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_test(NAME "integration/tst_reporter"
         COMMAND test_tst_reporter
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_reporter" PROPERTIES TIMEOUT 60)

# ---------- 平台 Session 单连接回环测试（编入被测源码，Core/Network/Test） ----------
add_executable(test_tst_session
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_session PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_session PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_session PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_session POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_session>
            "$<TARGET_FILE_DIR:test_tst_session>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_test(NAME "integration/tst_session"
         COMMAND test_tst_session
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_session" PROPERTIES TIMEOUT 60)

# ---------- 客户端 ClientSession 接入层回环测试（编入被测源码，Core/Network/Test） ----------
add_executable(test_tst_clientsession
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_clientsession.cpp"
    "${CMAKE_SOURCE_DIR}/monitor_client/src/clientsession.cpp"
    "${CMAKE_SOURCE_DIR}/monitor_client/include/client/clientsession.h"
)

target_include_directories(test_tst_clientsession PRIVATE
    "${CMAKE_SOURCE_DIR}/monitor_client/include"
)

target_link_libraries(test_tst_clientsession PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_clientsession PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_clientsession POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_clientsession>
            "$<TARGET_FILE_DIR:test_tst_clientsession>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_test(NAME "integration/tst_clientsession"
         COMMAND test_tst_clientsession
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_clientsession" PROPERTIES TIMEOUT 60)

# ---------- 客户端 ClientProtocol 协议适配层回环测试（编入被测源码，Core/Network/Test） ----------
add_executable(test_tst_clientprotocol
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_clientprotocol.cpp"
    "${CMAKE_SOURCE_DIR}/monitor_client/src/clientsession.cpp"
    "${CMAKE_SOURCE_DIR}/monitor_client/src/clientprotocol.cpp"
    "${CMAKE_SOURCE_DIR}/monitor_client/include/client/clientsession.h"
    "${CMAKE_SOURCE_DIR}/monitor_client/include/client/clientprotocol.h"
)

target_include_directories(test_tst_clientprotocol PRIVATE
    "${CMAKE_SOURCE_DIR}/monitor_client/include"
)

target_link_libraries(test_tst_clientprotocol PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_clientprotocol PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_clientprotocol POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_clientprotocol>
            "$<TARGET_FILE_DIR:test_tst_clientprotocol>"
            COMMAND_EXPAND_LISTS
            VERBATIM)

add_test(NAME "integration/tst_clientprotocol"
         COMMAND test_tst_clientprotocol
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_clientprotocol" PROPERTIES TIMEOUT 60)

# ---------- 平台 Gateway 多连接回环测试（编入被测源码，Core/Network/Test） ----------
add_executable(test_tst_gateway
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_gateway PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_gateway PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_gateway PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_gateway POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_gateway>
            "$<TARGET_FILE_DIR:test_tst_gateway>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_test(NAME "integration/tst_gateway"
         COMMAND test_tst_gateway
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_gateway" PROPERTIES TIMEOUT 60)

# ---------- DeviceSession 装配闭环集成测试（编入被测源码，离屏回环桩） ----------
add_executable(test_tst_device_session
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_device_session.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/device_session.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/reporter.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/device_manager.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/frame_source_factory.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/virtual_source.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/src/camera_source.cpp"
    "${CMAKE_SOURCE_DIR}/device_simulator/include/device_simulator/camera_source.h"
    "${CMAKE_SOURCE_DIR}/device_simulator/include/device_simulator/reporter.h"
    "${CMAKE_SOURCE_DIR}/device_simulator/include/device_simulator/device_session.h"
)

target_include_directories(test_tst_device_session PRIVATE
    "${CMAKE_SOURCE_DIR}/device_simulator/include"
)

target_link_libraries(test_tst_device_session PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Gui
    Qt6::Multimedia
    Qt6::Network
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_device_session PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_device_session POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_device_session>
            "$<TARGET_FILE_DIR:test_tst_device_session>"
            COMMAND_EXPAND_LISTS
            VERBATIM)

add_custom_command(TARGET test_tst_device_session POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:test_tst_device_session>/platforms"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_qt6_prefix}/plugins/platforms/qoffscreen.dll"
            "$<TARGET_FILE_DIR:test_tst_device_session>/platforms/"
            VERBATIM)

# JPEG 编码插件：QImageWriter 写 JPEG 依赖 imageformats/qjpeg.dll，缺则编码静默失败。
add_custom_command(TARGET test_tst_device_session POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:test_tst_device_session>/imageformats"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_qt6_prefix}/plugins/imageformats/qjpeg.dll"
            "$<TARGET_FILE_DIR:test_tst_device_session>/imageformats/"
            VERBATIM)

add_test(NAME "integration/tst_device_session"
         COMMAND test_tst_device_session
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_device_session" PROPERTIES TIMEOUT 60)

# ---------- DeviceRegistry 单元表操作测试（编入被测源码，Core/Network） ----------
add_executable(test_tst_device_registry
    "${CMAKE_CURRENT_SOURCE_DIR}/unit/tst_device_registry.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/registry.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/registry.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_device_registry PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_device_registry PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    GTest::gtest
    GTest::gtest_main
)

set_target_properties(test_tst_device_registry PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_device_registry POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_device_registry>
            "$<TARGET_FILE_DIR:test_tst_device_registry>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_test(NAME "unit/tst_device_registry"
         COMMAND test_tst_device_registry
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("unit/tst_device_registry" PROPERTIES TIMEOUT 60)

# ---------- DeviceRegistry 集成信号承接与目录应答回环测试（Gateway+Registry） ----------
add_executable(test_tst_registry
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_registry.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/registry.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/registry.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_registry PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_registry PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_registry PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_registry POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_registry>
            "$<TARGET_FILE_DIR:test_tst_registry>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_test(NAME "integration/tst_registry"
         COMMAND test_tst_registry
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_registry" PROPERTIES TIMEOUT 60)

# ---------- StreamDispatcher 单元订阅表操作测试（编入被测源码，Core/Network） ----------
add_executable(test_tst_dispatcher
    "${CMAKE_CURRENT_SOURCE_DIR}/unit/tst_dispatcher.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/dispatcher.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/dispatcher.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_dispatcher PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_dispatcher PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    GTest::gtest
    GTest::gtest_main
)

set_target_properties(test_tst_dispatcher PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_dispatcher POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_dispatcher>
            "$<TARGET_FILE_DIR:test_tst_dispatcher>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_test(NAME "unit/tst_dispatcher"
         COMMAND test_tst_dispatcher
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("unit/tst_dispatcher" PROPERTIES TIMEOUT 60)

# ---------- StreamDispatcher 集成订阅/转发回环测试（Gateway+Dispatcher） ----------
add_executable(test_tst_dispatcher_loop
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_dispatcher_loop.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/dispatcher.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/dispatcher.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_dispatcher_loop PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_dispatcher_loop PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_dispatcher_loop PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_dispatcher_loop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_dispatcher_loop>
            "$<TARGET_FILE_DIR:test_tst_dispatcher_loop>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_test(NAME "integration/tst_dispatcher_loop"
         COMMAND test_tst_dispatcher_loop
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_dispatcher_loop" PROPERTIES TIMEOUT 60)

# ---------- RecordStore 单元存储与检索测试（编入被测源码，Core/Network/Sql） ----------
add_executable(test_tst_recordstore
    "${CMAKE_CURRENT_SOURCE_DIR}/unit/tst_recordstore.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/recordstore.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/recordstore.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_recordstore PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_recordstore PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Sql
    GTest::gtest
)

set_target_properties(test_tst_recordstore PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_recordstore POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_recordstore>
            "$<TARGET_FILE_DIR:test_tst_recordstore>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_custom_command(TARGET test_tst_recordstore POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:test_tst_recordstore>/sqldrivers"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_qt6_prefix}/plugins/sqldrivers/qsqlite.dll"
            "$<TARGET_FILE_DIR:test_tst_recordstore>/sqldrivers/"
    VERBATIM)

add_test(NAME "unit/tst_recordstore"
         COMMAND test_tst_recordstore
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("unit/tst_recordstore" PROPERTIES TIMEOUT 60)

# ---------- RecordStore 集成信号承接与回放检索回环测试（Gateway+RecordStore） ----------
add_executable(test_tst_recordstore_loop
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_recordstore_loop.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/recordstore.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/recordstore.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_recordstore_loop PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_recordstore_loop PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Sql
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_recordstore_loop PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_recordstore_loop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_recordstore_loop>
            "$<TARGET_FILE_DIR:test_tst_recordstore_loop>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_custom_command(TARGET test_tst_recordstore_loop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:test_tst_recordstore_loop>/sqldrivers"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_qt6_prefix}/plugins/sqldrivers/qsqlite.dll"
            "$<TARGET_FILE_DIR:test_tst_recordstore_loop>/sqldrivers/"
    VERBATIM)

add_test(NAME "integration/tst_recordstore_loop"
         COMMAND test_tst_recordstore_loop
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_recordstore_loop" PROPERTIES TIMEOUT 60)

# ---------- AlertCenter 单元表操作测试（编入被测源码，Core/Network） ----------
add_executable(test_tst_alertcenter
    "${CMAKE_CURRENT_SOURCE_DIR}/unit/tst_alertcenter.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/alertcenter.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/alertcenter.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_alertcenter PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_alertcenter PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    GTest::gtest
    GTest::gtest_main
)

set_target_properties(test_tst_alertcenter PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_alertcenter POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_alertcenter>
            "$<TARGET_FILE_DIR:test_tst_alertcenter>"
            COMMAND_EXPAND_LISTS
            VERBATIM)

add_test(NAME "unit/tst_alertcenter"
         COMMAND test_tst_alertcenter
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("unit/tst_alertcenter" PROPERTIES TIMEOUT 60)

# ---------- AlertCenter 集成信号承接与告警广播回环测试（Gateway+AlertCenter） ----------
add_executable(test_tst_alertcenter_loop
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_alertcenter_loop.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/alertcenter.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/alertcenter.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_alertcenter_loop PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_alertcenter_loop PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_alertcenter_loop PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_alertcenter_loop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_alertcenter_loop>
            "$<TARGET_FILE_DIR:test_tst_alertcenter_loop>"
            COMMAND_EXPAND_LISTS
            VERBATIM)

add_test(NAME "integration/tst_alertcenter_loop"
         COMMAND test_tst_alertcenter_loop
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_alertcenter_loop" PROPERTIES TIMEOUT 60)

# ---------- ConfigCenter 单元配对表操作测试（编入被测源码，Core/Network） ----------
add_executable(test_tst_configcenter
    "${CMAKE_CURRENT_SOURCE_DIR}/unit/tst_configcenter.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/configcenter.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/configcenter.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_configcenter PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_configcenter PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    GTest::gtest
    GTest::gtest_main
)

set_target_properties(test_tst_configcenter PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_configcenter POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_configcenter>
            "$<TARGET_FILE_DIR:test_tst_configcenter>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_test(NAME "unit/tst_configcenter"
         COMMAND test_tst_configcenter
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("unit/tst_configcenter" PROPERTIES TIMEOUT 60)

# ---------- ConfigCenter 集成信号承接与配置下发回环测试（Gateway+ConfigCenter） ----------
add_executable(test_tst_configcenter_loop
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_configcenter_loop.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/configcenter.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/configcenter.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_configcenter_loop PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_configcenter_loop PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_configcenter_loop PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_configcenter_loop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_configcenter_loop>
            "$<TARGET_FILE_DIR:test_tst_configcenter_loop>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_test(NAME "integration/tst_configcenter_loop"
         COMMAND test_tst_configcenter_loop
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_configcenter_loop" PROPERTIES TIMEOUT 60)

# ---------- 平台装配体回环集成测试（Gateway + 全部下游模块，装配类统一接线） ----------
# 编入平台全部被测源码；自带 QCoreApplication/main，不链 gtest_main；AUTOMOC；
# RecordStore 依赖 SQLite，POST_BUILD 部署 qsqlite.dll。
add_executable(test_tst_platform_assembly
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/tst_platform_assembly.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/platform_assembly.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/registry.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/dispatcher.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/recordstore.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/alertcenter.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/configcenter.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/gateway.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/src/session.cpp"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/platform_assembly.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/registry.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/dispatcher.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/recordstore.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/alertcenter.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/configcenter.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/gateway.h"
    "${CMAKE_SOURCE_DIR}/platform_server/include/platform/session.h"
)

target_include_directories(test_tst_platform_assembly PRIVATE
    "${CMAKE_SOURCE_DIR}/platform_server/include"
)

target_link_libraries(test_tst_platform_assembly PRIVATE
    monitor_shared
    Qt6::Core
    Qt6::Network
    Qt6::Sql
    Qt6::Test
    GTest::gtest
)

set_target_properties(test_tst_platform_assembly PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
    AUTOMOC ON
)

add_custom_command(TARGET test_tst_platform_assembly POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:test_tst_platform_assembly>
            "$<TARGET_FILE_DIR:test_tst_platform_assembly>"
    COMMAND_EXPAND_LISTS
    VERBATIM)

add_custom_command(TARGET test_tst_platform_assembly POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:test_tst_platform_assembly>/sqldrivers"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_qt6_prefix}/plugins/sqldrivers/qsqlite.dll"
            "$<TARGET_FILE_DIR:test_tst_platform_assembly>/sqldrivers/"
    VERBATIM)

add_test(NAME "integration/tst_platform_assembly"
         COMMAND test_tst_platform_assembly
         WORKING_DIRECTORY "${TEST_OUTPUT_DIR}")
set_tests_properties("integration/tst_platform_assembly" PROPERTIES TIMEOUT 60)

# ============================================================================
# 摄像头源本机手工测试（外设相关）
#
# 默认 OFF：不编译、不注册 CTest，CI 跑 ctest 不会执行。
# 本机需要时显式开启：
#   cmake -S . -B build -DBUILD_CAMERA_TESTS=ON -DCMAKE_TOOLCHAIN_FILE=...
# 编译目标 test_tst_camera_source；刻意不调用 add_test()，故不进 CTest 注册表。
# ============================================================================
option(BUILD_CAMERA_TESTS "Build CameraSource manual tests (camera-dependent; NOT registered to CTest/CI)" OFF)

if(BUILD_CAMERA_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Multimedia)

    add_executable(test_tst_camera_source
        "${CMAKE_CURRENT_SOURCE_DIR}/manual/tst_camera_source.cpp"
        "${CMAKE_SOURCE_DIR}/device_simulator/src/camera_source.cpp"
        "${CMAKE_SOURCE_DIR}/device_simulator/src/virtual_source.cpp"
        "${CMAKE_SOURCE_DIR}/device_simulator/include/device_simulator/camera_source.h"
    )

    target_include_directories(test_tst_camera_source PRIVATE
        "${CMAKE_SOURCE_DIR}/device_simulator/include"
    )

    target_link_libraries(test_tst_camera_source PRIVATE
        monitor_shared
        Qt6::Gui
        Qt6::Multimedia
        GTest::gtest
    )

    set_target_properties(test_tst_camera_source PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${TEST_OUTPUT_DIR}"
        AUTOMOC ON
    )

    add_custom_command(TARGET test_tst_camera_source POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_RUNTIME_DLLS:test_tst_camera_source>
                "$<TARGET_FILE_DIR:test_tst_camera_source>"
        COMMAND_EXPAND_LISTS
        VERBATIM)

    # 平台插件：摄像头测试走默认 windows 平台（offscreen 无头平台枚举不到设备）。
    add_custom_command(TARGET test_tst_camera_source POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
                "$<TARGET_FILE_DIR:test_tst_camera_source>/platforms"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${_qt6_prefix}/plugins/platforms/qwindows.dll"
                "$<TARGET_FILE_DIR:test_tst_camera_source>/platforms/"
        VERBATIM)

    # Multimedia 后端插件：缺它则无可用后端，videoInputs 枚举为空（Release 口径；
    # Debug 插件名 qwindowsd.dll / windowsmediaplugind.dll 待补）。
    add_custom_command(TARGET test_tst_camera_source POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
                "$<TARGET_FILE_DIR:test_tst_camera_source>/multimedia"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${_qt6_prefix}/plugins/multimedia/windowsmediaplugin.dll"
                "$<TARGET_FILE_DIR:test_tst_camera_source>/multimedia/"
        VERBATIM)

    message(STATUS "摄像头源本机手工测试已启用：test_tst_camera_source（未注册 CTest，不进 CI）")
endif()
