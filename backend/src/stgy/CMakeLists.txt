add_library(ems_strategy_core STATIC
    strategy.cpp
    engine.cpp
    dispatch/control.cpp
    dispatch/manual.cpp
    dispatch/plan.cpp
    dispatch/remote.cpp
    power/allocation.cpp
    power/settings.cpp
    power/telemetry.cpp
    power/limits.cpp
    power/demand.cpp
    power/export.cpp
    power/overload.cpp
    power/backup.cpp
    power/soc.cpp
    power/interlock.cpp
    power/loss.cpp
)
target_include_directories(
    ems_strategy_core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/.."
           "${CMAKE_SOURCE_DIR}/third_party/libmodbuspp/3rdparty/json/single_include"
)
target_compile_features(ems_strategy_core PUBLIC cxx_std_17)

add_library(ems_strategy_runtime STATIC bindings.cpp runner.cpp)
set_target_properties(
    ems_strategy_core ems_strategy_runtime PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES
)
target_link_libraries(ems_strategy_runtime PUBLIC ems_strategy_core ems_database_mysql)
get_target_property(_ems_mysql_available ems_database_mysql EMS_MYSQL_AVAILABLE)
if(_ems_mysql_available AND TARGET ems_rtdb)
    add_executable(ems-strategy main.cpp)
    set_target_properties(ems-strategy PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
    target_link_libraries(ems-strategy PRIVATE ems_strategy_runtime ems_rtdb Threads::Threads)
    ems_copy_mysql_runtime(ems-strategy)
    ems_copy_directory_runtime_dependencies()
endif()
