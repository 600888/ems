# 动态协议插件集成测试，覆盖 ABI、实例生命周期和网络读写。

ems_set_output_directories("${CMAKE_BINARY_DIR}/tests")

if(TARGET proto_iec61850)
    add_executable(test_iec61850_runtime iec61850_runtime_test.cpp)
    target_include_directories(
        test_iec61850_runtime SYSTEM
        PRIVATE "${EMS_BACKEND_ROOT}/third_party/libmodbuspp/3rdparty/json/single_include"
    )
    target_link_libraries(test_iec61850_runtime PRIVATE ems_protocol_runtime ems_libiec61850)
    target_compile_definitions(
        test_iec61850_runtime PRIVATE EMS_IEC61850_PLUGIN="$<TARGET_FILE:proto_iec61850>"
    )
    set_target_properties(
        test_iec61850_runtime PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES
    )
    add_dependencies(test_iec61850_runtime proto_iec61850)
    foreach(
        scenario IN
        ITEMS lazy_load
              invalid_config
              scalar
              dataset
              quality
              buffer_retry
              reconnect
              model_validation
              limits
              settings
              partial_access
              budget
              concurrent_instances
              report_urcb
              report_brcb
              report_fallback
              report_reconnect
              report_faults
              report_queue
              report_ownership
              report_integrity
              report_isolation
              command_attribute
              command_models
              command_reports
              command_rejections
              command_budget
              command_timeout
              command_expired
              command_validation
              command_disconnect
              server_readonly
              server_reports
              server_lifecycle
              server_connections
              server_image
    )
        add_test(NAME iec61850_${scenario} COMMAND test_iec61850_runtime ${scenario})
        set_tests_properties(iec61850_${scenario} PROPERTIES TIMEOUT 30)
    endforeach()
    if(EMS_PROTOCOL_RUNTIME_DEPENDENCIES)
        ems_copy_runtime_files(test_iec61850_runtime ${EMS_PROTOCOL_RUNTIME_DEPENDENCIES})
    endif()
endif()

if(TARGET proto_dlt698)
    add_executable(test_dlt698_runtime dlt698_runtime_test.cpp)
    target_include_directories(
        test_dlt698_runtime SYSTEM
        PRIVATE "${EMS_BACKEND_ROOT}/third_party/libmodbuspp/3rdparty/json/single_include"
    )
    target_link_libraries(test_dlt698_runtime PRIVATE ems_protocol_runtime ems_dlt698_stack)
    target_compile_definitions(
        test_dlt698_runtime PRIVATE EMS_DLT698_PLUGIN="$<TARGET_FILE:proto_dlt698>"
    )
    set_target_properties(test_dlt698_runtime PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
    if(MINGW)
        target_compile_options(test_dlt698_runtime PRIVATE -Wa,-mbig-obj)
    endif()
    add_dependencies(test_dlt698_runtime proto_dlt698)
    foreach(
        scenario IN
        ITEMS lazy_load
              invalid_config
              client_read
              client_write
              server_buffer
              lifecycle
              connection_failures
    )
        add_test(NAME dlt698_${scenario} COMMAND test_dlt698_runtime ${scenario})
        set_tests_properties(dlt698_${scenario} PROPERTIES TIMEOUT 30)
    endforeach()
endif()

if(TARGET proto_modbus)
    add_executable(test_protocol_runtime protocol_runtime_test.cpp)

    target_include_directories(
        test_protocol_runtime
        PRIVATE "${EMS_BACKEND_ROOT}/third_party/libmodbuspp/3rdparty/json/single_include"
    )

    target_link_libraries(
        test_protocol_runtime PRIVATE ems_protocol_runtime ems_libmodbus Threads::Threads
    )

    set_target_properties(
        test_protocol_runtime
        PROPERTIES CXX_STANDARD 17
                   CXX_STANDARD_REQUIRED YES
                   CXX_EXTENSIONS NO
    )

    foreach(kind IN ITEMS normal bad_abi null_create missing_symbol)
        add_library(protocol_fixture_${kind} MODULE plugin_fixture.cpp)

        target_include_directories(protocol_fixture_${kind} PRIVATE "${EMS_BACKEND_ROOT}/include")

        target_compile_definitions(protocol_fixture_${kind} PRIVATE EMS_BUILD_PROTOCOL_PLUGIN)

        set_target_properties(
            protocol_fixture_${kind}
            PROPERTIES CXX_STANDARD 17
                       CXX_STANDARD_REQUIRED YES
                       CXX_EXTENSIONS NO
        )
    endforeach()

    target_compile_definitions(protocol_fixture_bad_abi PRIVATE EMS_TEST_BAD_ABI)

    target_compile_definitions(protocol_fixture_null_create PRIVATE EMS_TEST_NULL_CREATE)

    target_compile_definitions(protocol_fixture_missing_symbol PRIVATE EMS_TEST_MISSING_SYMBOL)
    add_dependencies(
        test_protocol_runtime proto_modbus protocol_fixture_normal protocol_fixture_bad_abi
        protocol_fixture_null_create protocol_fixture_missing_symbol
    )

    target_compile_definitions(
        test_protocol_runtime
        PRIVATE EMS_REAL_PLUGIN="$<TARGET_FILE:proto_modbus>"
                EMS_NORMAL_PLUGIN="$<TARGET_FILE:protocol_fixture_normal>"
                EMS_BAD_ABI_PLUGIN="$<TARGET_FILE:protocol_fixture_bad_abi>"
                EMS_NULL_PLUGIN="$<TARGET_FILE:protocol_fixture_null_create>"
                EMS_MISSING_PLUGIN="$<TARGET_FILE:protocol_fixture_missing_symbol>"
    )

    foreach(
        scenario IN
        ITEMS lazy_load
              aliases
              concurrent_load
              failures
              client_types
              client_writes
              server_readonly
              buffer_retry
              rtu_config
              legacy_config
              batch_boundaries
              failed_stop
              instance_routing
    )

        add_test(NAME protocol_${scenario} COMMAND test_protocol_runtime ${scenario})
        set_tests_properties(protocol_${scenario} PROPERTIES TIMEOUT 30)
    endforeach()

    if(EMS_PROTOCOL_RUNTIME_DEPENDENCIES)
        ems_copy_runtime_files(test_protocol_runtime ${EMS_PROTOCOL_RUNTIME_DEPENDENCIES})
    endif()

endif()

if(TARGET proto_iec104)
    add_executable(test_iec104_runtime iec104_runtime_test.cpp)

    target_include_directories(
        test_iec104_runtime SYSTEM
        PRIVATE "${EMS_BACKEND_ROOT}/third_party/libmodbuspp/3rdparty/json/single_include"
    )

    target_link_libraries(
        test_iec104_runtime PRIVATE ems_protocol_runtime ems_lib60870 Threads::Threads
    )

    set_target_properties(
        test_iec104_runtime
        PROPERTIES CXX_STANDARD 17
                   CXX_STANDARD_REQUIRED YES
                   CXX_EXTENSIONS NO
    )

    target_compile_definitions(
        test_iec104_runtime PRIVATE EMS_IEC104_PLUGIN="$<TARGET_FILE:proto_iec104>"
    )
    add_dependencies(test_iec104_runtime proto_iec104)

    foreach(
        scenario IN
        ITEMS lazy_load
              config
              monitoring_types
              client_cache
              time_and_window
              commands
              commands_activation_confirmation
              command_timeout
              server
              server_control
              buffer_retry
              reconnect
              concurrent_instances
    )

        add_test(NAME iec104_${scenario} COMMAND test_iec104_runtime ${scenario})
        set_tests_properties(iec104_${scenario} PROPERTIES TIMEOUT 30)
    endforeach()

    if(EMS_PROTOCOL_RUNTIME_DEPENDENCIES)
        ems_copy_runtime_files(test_iec104_runtime ${EMS_PROTOCOL_RUNTIME_DEPENDENCIES})
    endif()
endif()

# DL/T645 动态 ABI 集成测试；用本地回环验证真实协议帧与实例隔离。
if(TARGET proto_dlt645)
    add_executable(test_dlt645_runtime dlt645_runtime_test.cpp)
    target_include_directories(
        test_dlt645_runtime SYSTEM
        PRIVATE "${EMS_BACKEND_ROOT}/third_party/libmodbuspp/3rdparty/json/single_include"
    )
    target_link_libraries(
        test_dlt645_runtime PRIVATE ems_protocol_runtime ems_dlt645_stack ems_dlt645_asio
    )
    target_compile_definitions(
        test_dlt645_runtime PRIVATE EMS_DLT645_PLUGIN="$<TARGET_FILE:proto_dlt645>"
    )
    set_target_properties(
        test_dlt645_runtime
        PROPERTIES CXX_STANDARD 17
                   CXX_STANDARD_REQUIRED YES
                   CXX_EXTENSIONS NO
    )
    add_dependencies(test_dlt645_runtime proto_dlt645)
    foreach(
        scenario IN
        ITEMS lazy_load
              invalid_config
              client_classes
              multi_meter
              client_writes
              server_readonly
              buffer_retry
              reconnect
              legacy_rtu
              concurrent_instances
    )
        add_test(NAME dlt645_${scenario} COMMAND test_dlt645_runtime ${scenario})
        set_tests_properties(dlt645_${scenario} PROPERTIES TIMEOUT 30)
    endforeach()
endif()

ems_copy_directory_runtime_dependencies()
