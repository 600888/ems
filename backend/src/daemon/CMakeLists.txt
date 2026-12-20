# ems-daemon：EMS 子进程守护与管理器。
#
# 平台相关实现分文件编译：
#   process_posix.cpp — Linux：fork/execve/waitpid/pid 文件锁/信号；
#   process_win32.cpp — Windows：CreateProcessW/WaitForSingleObject/命名互斥量/控制台事件。
# 公共逻辑（配置解析、重启策略、主循环）与平台无关。
set(EMS_DAEMON_COMMON_SRC process.cpp process_manager.cpp pid_file.cpp daemon_log.cpp)
if(WIN32)
    set(EMS_DAEMON_PLATFORM_SRC process_win32.cpp)
else()
    set(EMS_DAEMON_PLATFORM_SRC process_posix.cpp)
endif()

add_executable(
    ems-daemon ${EMS_DAEMON_COMMON_SRC} ${EMS_DAEMON_PLATFORM_SRC} main.cpp startup_schema.cpp
)

# 头文件来源：公共接口（include/）、进程内公共实现（src/common/log 等）、
# 以及 spdlog、nlohmann/json 两个纯头文件第三方库。
target_include_directories(
    ems-daemon
    PRIVATE ${CMAKE_SOURCE_DIR}/include ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party
            ${CMAKE_SOURCE_DIR}/third_party/libmodbuspp/3rdparty/json/single_include
)

find_package(Threads REQUIRED)

target_link_libraries(ems-daemon PRIVATE Threads::Threads)

# SQLAlchemy 离线导出，部署端无需 Python。只执行与守护进程一起构建的两份 SQL。
foreach(schema IN ITEMS ems ems_web)
    set(sql "${CMAKE_SOURCE_DIR}/data/mysql/${schema}.sql")
    configure_file("${sql}" "${CMAKE_BINARY_DIR}/data/mysql/${schema}.sql" COPYONLY)
    file(SHA256 "${sql}" digest)
    string(TOUPPER "${schema}" name)
    target_compile_definitions(ems-daemon PRIVATE ${name}_SQL_SHA256="${digest}")
    install(
        FILES "${sql}"
        DESTINATION data/mysql
        COMPONENT EMSDaemon
    )
endforeach()

get_target_property(has_mysql ems_database_mysql EMS_MYSQL_AVAILABLE)
if(has_mysql)
    target_compile_definitions(ems-daemon PRIVATE EMS_DAEMON_MYSQL)
    target_include_directories(ems-daemon SYSTEM PRIVATE ${EMS_DATABASE_MYSQL_INCLUDE_DIR})
    target_link_libraries(
        ems-daemon PRIVATE ems_database_configuration ems_common_codec
                           ${EMS_DATABASE_MYSQL_LIBRARY}
    )
    ems_copy_mysql_runtime(ems-daemon)
endif()

set_target_properties(
    ems-daemon
    PROPERTIES CXX_STANDARD 20
               CXX_STANDARD_REQUIRED YES
               CXX_EXTENSIONS NO
)

ems_copy_directory_runtime_dependencies()
