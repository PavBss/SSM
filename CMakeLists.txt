cmake_minimum_required(VERSION 3.25)

project(SyntropicSystemMonitor VERSION 0.1.0 LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "Syntropic System Monitor currently supports Windows 10/11 x64 only.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Syntropic System Monitor requires a 64-bit toolchain.")
endif()
if(NOT MINGW)
    message(FATAL_ERROR "Build Syntropic System Monitor with a MinGW-w64 toolchain.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.10 REQUIRED COMPONENTS Core Widgets Sql)

add_library(ssm_core
    src/core/metrics.cpp
    src/diagnostics/diagnostic_engine.cpp
    src/monitoring/history_buffer.cpp
    src/monitoring/monitor_worker.cpp
    src/monitoring/monitor_worker.h
    src/monitoring/monitoring_engine.cpp
    src/monitoring/monitoring_engine.h
    src/reporting/report_exporter.cpp
    src/storage/session_repository.cpp
    src/platform/windows/pdh_collector.cpp
    src/platform/windows/process_collector.cpp
    src/platform/windows/system_collector.cpp
)
target_include_directories(ssm_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(ssm_core PUBLIC Qt6::Core Qt6::Sql pdh iphlpapi psapi dxgi advapi32)
target_compile_definitions(ssm_core PUBLIC _WIN32_WINNT=0x0A00)
target_compile_options(ssm_core PRIVATE -Wall -Wextra -Wpedantic)

add_library(ssm_ui
    src/ui/main_window.cpp
    src/ui/main_window.h
    src/ui/live_value_label.cpp
    src/ui/live_value_label.h
    src/ui/process_table_model.cpp
    src/ui/process_tree_model.cpp
    src/ui/history_chart.cpp
    src/ui/event_session_models.cpp
)
target_include_directories(ssm_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(ssm_ui PUBLIC ssm_core Qt6::Widgets)
target_compile_options(ssm_ui PRIVATE -Wall -Wextra -Wpedantic)

add_executable(ssm WIN32 src/main.cpp)
target_link_libraries(ssm PRIVATE ssm_ui)
target_compile_options(ssm PRIVATE -Wall -Wextra -Wpedantic)

add_executable(ssm_benchmark benchmarks/ssm_benchmark.cpp)
target_link_libraries(ssm_benchmark PRIVATE ssm_ui psapi)
target_compile_options(ssm_benchmark PRIVATE -Wall -Wextra -Wpedantic)

add_executable(ssm_tests tests/core_tests.cpp)
target_include_directories(ssm_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ssm_tests PRIVATE ssm_ui)
target_compile_options(ssm_tests PRIVATE -Wall -Wextra -Wpedantic -UNDEBUG)

enable_testing()
add_test(NAME ssm_tests COMMAND ssm_tests)

install(TARGETS ssm RUNTIME DESTINATION .)

get_target_property(SSM_QT_CORE_DLL Qt6::Core IMPORTED_LOCATION_RELEASE)
if(NOT SSM_QT_CORE_DLL)
    get_target_property(SSM_QT_CORE_DLL Qt6::Core IMPORTED_LOCATION)
endif()
get_filename_component(SSM_QT_BIN_DIR "${SSM_QT_CORE_DLL}" DIRECTORY)
get_filename_component(SSM_QT_PREFIX "${SSM_QT_BIN_DIR}/.." ABSOLUTE)
get_filename_component(SSM_COMPILER_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
set_tests_properties(ssm_tests PROPERTIES
    ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:${SSM_QT_BIN_DIR};PATH=path_list_prepend:${SSM_COMPILER_BIN_DIR};QT_PLUGIN_PATH=set:${SSM_QT_PREFIX}/plugins"
)
