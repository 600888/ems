#pragma once

#include <string>

namespace ems::daemon {

/**
 * @brief 在拉起子进程前按打包的 SQL 补齐工程库和 Web 库缺失的 MySQL 表。
 * @param[in] config_path 数据库 JSON 配置路径，相对路径以 EMS_ROOT 为基准。
 * @param[out] error 失败时返回不含凭据的诊断信息。
 * @return 两库检查成功返回 true。失败返回 false，已创建的表保留，重启可继续。
 */
bool ensure_startup_schema(const std::string& config_path, std::string& error);

}  // namespace ems::daemon
