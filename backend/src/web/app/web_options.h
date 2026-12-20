#pragma once
#include <common/database/mysql_database.h>

#include <memory>
#include <vector>

#include "web/transport/json.h"

namespace ems::web {
class SessionService;

struct WebOptions {
    std::string host{"127.0.0.1"};
    unsigned short port{8080};
    std::string allowed_origin{"http://127.0.0.1:8080"};
    std::vector<std::string> allowed_origins;
    std::string database_config;
    std::string identity_key_file;
    std::string document_root;
    std::string realtime_config;
    std::string timeseries_config;
    std::string realtime_scope_code{"station001"};
    /// 实时库命令就绪提示端点；为空时由采集侧扫描补偿。
    std::string command_endpoint;
    std::string workspace{"web-upload"};
    std::size_t io_threads{2}, workers{4}, queue_size{128}, import_workers{1}, import_queue_size{8};
    int request_timeout_ms{5000}, import_timeout_ms{30000}, audit_retention_days{180};
    bool secure_cookie{false};
};

/** @brief 读取并校验 Web 运行配置，不包含账号数据。
 * @param[in] path UTF-8 配置路径。
 * @return 已校验选项；不连接数据库。
 */
WebOptions load_web_options(const std::string& path);

/** @brief 装配并运行 Web，返回前所有工作线程已退出。
 * @param[in] options 已校验配置。
 * @return 正常退出为 0，启动错误抛异常。
 */
int run_web(const WebOptions& options);

/** @brief 使用显式数据库上下文运行 HTTP 入口，允许集成测试注入公共测试驱动。
 * @param[in] options 已校验运行选项。
 * @param[in] database 独立公共数据库上下文。
 * @param[in] identity 可选显式测试服务，共享所有权；未提供时使用数据库身份仓储和受限密钥。
 * @return 正常退出为 0。
 */
int run_web_with_database(const WebOptions& options, database::MySqlDatabaseContext database,
                          std::shared_ptr<SessionService> identity = {});
}  // namespace ems::web
