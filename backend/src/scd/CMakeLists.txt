# 周期存储使用配置库、实时库和公共时序接口；ZeroMQ 事件消费为可选能力。

add_library(
    ems_storage_core STATIC
    storage.cpp
    storage.h
    sampling.cpp
    sampling.h
    telemetry_feed.h
    outbox_publisher.cpp
    outbox_publisher.h
    alarm_archiver.cpp
    alarm_archiver.h
)

target_include_directories(ems_storage_core PUBLIC ${CMAKE_SOURCE_DIR}/include)

target_include_directories(
    ems_storage_core
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
            ${CMAKE_SOURCE_DIR}/third_party/libmodbuspp/3rdparty/json/single_include
)

target_link_libraries(
    ems_storage_core
    PUBLIC ems_common_core ems_messaging_api ems_database_api ems_timeseries_api ems::rtdb
    PRIVATE ems_common_codec
)

set_target_properties(
    ems_storage_core
    PROPERTIES CXX_STANDARD 17
               CXX_STANDARD_REQUIRED YES
               CXX_EXTENSIONS NO
)

option(EMS_STORAGE_WITH_NATIVE "Build ems-storage with MySQL and RTDB" ON)

if(EMS_STORAGE_WITH_NATIVE)
    get_target_property(_ems_mysql_available ems_database_mysql EMS_MYSQL_AVAILABLE)
    if(_ems_mysql_available)

        add_library(
            ems_storage_native STATIC storage_options.cpp storage_options.h native_adapters.h
        )

        target_include_directories(ems_storage_native PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

        target_link_libraries(
            ems_storage_native
            PUBLIC ems_storage_core ems_database_mysql ems_timeseries ems_rtdb
            PRIVATE ems_common_codec Threads::Threads
        )
        if(TARGET ems_zmq_messaging)
            target_sources(ems_storage_native PRIVATE zmq_telemetry.cpp)
            target_link_libraries(ems_storage_native PRIVATE ems_zmq_messaging)
        endif()

        if(WIN32)
            target_link_libraries(ems_storage_native PRIVATE ws2_32)
        endif()

        set_target_properties(
            ems_storage_native
            PROPERTIES CXX_STANDARD 17
                       CXX_STANDARD_REQUIRED YES
                       CXX_EXTENSIONS NO
        )

        add_executable(ems-storage main.cpp)
        ems_copy_mysql_runtime(ems-storage)
        ems_copy_taos_runtime(ems-storage)

        target_include_directories(ems-storage PRIVATE ${CMAKE_SOURCE_DIR}/third_party)
        target_link_libraries(ems-storage PRIVATE ems_storage_native Threads::Threads)

        set_target_properties(
            ems-storage
            PROPERTIES CXX_STANDARD 17
                       CXX_STANDARD_REQUIRED YES
                       CXX_EXTENSIONS NO
        )
    else()
        message(STATUS "ems-storage native process disabled: MySQL client missing")
    endif()
endif()

ems_copy_directory_runtime_dependencies()
