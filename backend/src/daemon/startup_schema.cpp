#include "startup_schema.h"

#ifdef EMS_DAEMON_MYSQL
#include <common/codec/digest.h>
#include <common/database/mysql_database.h>
#include <mysql.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "common/log/default_logger.hpp"
#include "util/env.hpp"
#endif

namespace ems::daemon {
#ifdef EMS_DAEMON_MYSQL
namespace {

struct Table {
    std::string name;
    std::string ddl;
};

using Tables = std::vector<Table>;

std::filesystem::path utf8_path(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

Tables load_tables(const std::string& file, const char* digest) {
    const auto path = utf8_path(dataPath()) / "mysql" / file;
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("无法读取 data/mysql/" + file);

    const std::string sql(std::istreambuf_iterator<char>{input}, {});
    if (codec::sha256(sql) != digest)
        throw std::runtime_error("data/mysql/" + file + " 与守护进程构建时的 SQL 不一致");

    // 仅解析 SQLAlchemy 导出器的固定格式，每个语句包含一张表及其全部索引。
    constexpr std::string_view prefix = "CREATE TABLE IF NOT EXISTS ";
    std::string_view remaining(sql);
    Tables tables;
    while (!remaining.empty()) {
        const auto end = remaining.find(";\n");
        const auto name_end = remaining.find(" (");
        if (!remaining.starts_with(prefix) || end == remaining.npos || name_end >= end ||
            name_end <= prefix.size())
            throw std::runtime_error("建表 SQL 格式错误: " + file);

        tables.push_back({std::string(remaining.substr(prefix.size(), name_end - prefix.size())),
                          std::string(remaining.substr(0, end))});
        remaining.remove_prefix(end + 2);
    }

    if (tables.empty()) throw std::runtime_error("建表 SQL 为空: " + file);

    return tables;
}

void check_mysql(MYSQL* db, bool success, const std::string& action) {
    if (!success)
        throw std::runtime_error(action + "失败 (MySQL " + std::to_string(mysql_errno(db)) + ")");
}

Tables missing_tables(MYSQL* db, const std::string& schema, const Tables& expected,
                      const Tables& other) {
    check_mysql(db, mysql_select_db(db, schema.c_str()) == 0, "选择数据库 " + schema);
    check_mysql(db, mysql_query(db, "SHOW FULL TABLES") == 0, "查询表清单 " + schema);
    std::unique_ptr<MYSQL_RES, decltype(&mysql_free_result)> result(mysql_store_result(db),
                                                                    mysql_free_result);
    check_mysql(db, result != nullptr, "读取表清单 " + schema);
    std::unordered_set<std::string> existing;
    std::unordered_set<std::string> views;
    while (auto row = mysql_fetch_row(result.get())) {
        existing.emplace(row[0]);
        if (std::string_view(row[1]) != "BASE TABLE") views.emplace(row[0]);
    }

    for (const auto& table : other) {
        if (existing.contains(table.name))
            throw std::runtime_error("工程库与 Web 库表混用: " + schema + "." + table.name);
    }

    Tables missing;
    for (const auto& table : expected) {
        if (views.contains(table.name))
            throw std::runtime_error("同名对象并非业务表: " + schema + "." + table.name);
        if (!existing.contains(table.name)) missing.push_back(table);
    }

    return missing;
}

void create_missing(MYSQL* db, const std::string& schema, const Tables& missing) {
    if (!missing.empty())
        check_mysql(db, mysql_select_db(db, schema.c_str()) == 0, "选择数据库 " + schema);

    for (const auto& table : missing) {
        check_mysql(db, mysql_query(db, table.ddl.c_str()) == 0,
                    "补建表 " + schema + "." + table.name);
        LOG_INFO("已补建表 {}.{}", schema, table.name);
    }

    LOG_INFO("数据库 {} 检查完成，补建 {} 张表", schema, missing.size());
}

void prepare_schema(const database::MySqlConnectionOptions& options) {
    const auto engineering = load_tables("ems.sql", EMS_SQL_SHA256);
    const auto web = load_tables("ems_web.sql", EMS_WEB_SQL_SHA256);
    // 使用短连接，不在业务连接池事务中运行会隐式提交的 DDL。
    std::unique_ptr<MYSQL, decltype(&mysql_close)> handle(mysql_init(nullptr), mysql_close);
    MYSQL* db = handle.get();
    if (!db) throw std::runtime_error("初始化 MySQL 客户端失败");

    for (auto option : {MYSQL_OPT_CONNECT_TIMEOUT, MYSQL_OPT_READ_TIMEOUT, MYSQL_OPT_WRITE_TIMEOUT})
        check_mysql(db, mysql_options(db, option, &options.io_timeout_seconds) == 0, "设置超时");

    check_mysql(db,
                mysql_real_connect(db, options.host.c_str(), options.user.c_str(),
                                   options.password.c_str(), nullptr, options.port, nullptr, 0),
                "连接 MySQL");
    check_mysql(db, mysql_set_character_set(db, "utf8mb4") == 0, "设置字符集");
    if (mysql_get_server_version(db) < 80016 ||
        std::string_view(mysql_get_server_info(db)).find("MariaDB") != std::string_view::npos)
        throw std::runtime_error("补表需要 MySQL 8.0.16 或更高版本");

    // 两个目标库都必须可访问且相互独立，检查完成后才允许执行第一条 DDL。
    const auto missing = missing_tables(db, options.database, engineering, web);
    const auto missing_web = missing_tables(db, "ems_web", web, engineering);
    create_missing(db, options.database, missing);
    create_missing(db, "ems_web", missing_web);
}

}  // namespace
#endif

bool ensure_startup_schema(const std::string& config_path, std::string& error) {
#ifdef EMS_DAEMON_MYSQL
    try {
        const auto path = utf8_path(rootPath()) / utf8_path(config_path);
        const auto utf8 = path.u8string();
        auto options = database::load_mysql_options(std::string(utf8.begin(), utf8.end()));
        if (!core::is_ok(options)) throw std::runtime_error("无法加载数据库配置 " + config_path);

        const auto& config = core::value_of(options);
        auto name = config.database;
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (name == "ems_web" || name == "mysql" || name == "sys" || name == "information_schema" ||
            name == "performance_schema" || name.find('\0') != std::string::npos)
            throw std::runtime_error("工程库不能指向 Web 库或系统库");

        prepare_schema(config);
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
#else
    (void)config_path;
    error = "守护进程未编译 MySQL 支持";
    return false;
#endif
}

}  // namespace ems::daemon
