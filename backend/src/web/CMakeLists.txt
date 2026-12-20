# 各模块自己拥有源码集合；新增文件由 CMake 自动检测，无需手工维护 cpp 清单。
function(ems_web_library target directory)
    file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${directory}/*.cpp")
    add_library(${target} STATIC ${sources})
    target_include_directories(
        ${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/.."
                         "${CMAKE_SOURCE_DIR}/third_party/libmodbuspp/3rdparty/json/single_include"
    )
    target_link_libraries(${target} PUBLIC ems_common_core)
    set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
endfunction()

ems_web_library(ems_web_transport "${CMAKE_CURRENT_SOURCE_DIR}/transport")
ems_web_library(ems_web_platform "${CMAKE_CURRENT_SOURCE_DIR}/platform")
ems_web_library(ems_web_identity "${CMAKE_CURRENT_SOURCE_DIR}/modules/identity")
ems_web_library(ems_web_device "${CMAKE_CURRENT_SOURCE_DIR}/modules/device")
add_library(ems_web_wiring STATIC modules/wiring/wiring_service.cpp)
target_sources(ems_web_device PRIVATE modules/wiring/document.cpp)
target_link_libraries(ems_web_wiring PUBLIC ems_web_device)
set_target_properties(ems_web_wiring PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
ems_web_library(ems_web_health "${CMAKE_CURRENT_SOURCE_DIR}/modules/health")
ems_web_library(ems_web_history "${CMAKE_CURRENT_SOURCE_DIR}/modules/history")
ems_web_library(ems_web_alarm "${CMAKE_CURRENT_SOURCE_DIR}/modules/alarm")
ems_web_library(ems_web_strategy "${CMAKE_CURRENT_SOURCE_DIR}/modules/strategy")
ems_web_library(ems_web_runtime "${CMAKE_CURRENT_SOURCE_DIR}/modules/runtime")
ems_web_library(ems_web_app "${CMAKE_CURRENT_SOURCE_DIR}/app")

target_link_libraries(
    ems_web_platform
    PUBLIC ems_web_transport Threads::Threads
    PRIVATE ems_argon2
)
if(WIN32)
    target_link_libraries(ems_web_platform PRIVATE bcrypt advapi32)
else()
    find_package(OpenSSL REQUIRED)
    target_link_libraries(ems_web_platform PRIVATE OpenSSL::Crypto)
endif()
target_link_libraries(ems_web_identity PUBLIC ems_web_platform ems_database_mysql)
target_link_libraries(ems_web_device PUBLIC ems_web_identity ems_database_mysql ems_config_core)
if(TARGET miniz::miniz)
    target_link_libraries(ems_web_device PRIVATE miniz::miniz)
else()
    target_link_libraries(ems_web_device PRIVATE miniz)
endif()
target_link_libraries(ems_web_health PUBLIC ems_web_transport)
target_link_libraries(ems_web_history PUBLIC ems_web_device ems_timeseries)
target_link_libraries(ems_web_alarm PUBLIC ems_web_device ems_timeseries ems_rtdb)
target_link_libraries(ems_web_runtime PUBLIC ems_web_device ems_rtdb ems_web_history)
target_link_libraries(ems_web_strategy PUBLIC ems_web_device ems_strategy_core)
target_link_libraries(
    ems_web_app
    PUBLIC ems_web_device
           ems_web_health
           ems_web_runtime
           ems_web_alarm
           ems_web_strategy
           ems_web_wiring
           drogon
)

file(GLOB entry_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
add_executable(ems-web ${entry_sources})
target_include_directories(ems-web PRIVATE ${CMAKE_SOURCE_DIR}/third_party)
target_link_libraries(ems-web PRIVATE ems_web_app Threads::Threads)
set_target_properties(ems-web PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
ems_copy_mysql_runtime(ems-web)
ems_copy_taos_runtime(ems-web)

ems_copy_directory_runtime_dependencies()
