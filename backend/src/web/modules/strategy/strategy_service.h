#pragma once
#include "web/modules/device/application/device_service.h"

namespace ems::web {
/** @brief 执行策略读取或单次持久变更。
 * @param[in,out] db 公共数据库。 @param[in] path 注册路由。
 * @param[in] body 请求体。 @param[in] actor 当前用户。 @param[in] ctx 调用期限。
 * @return 授权域的完整工作区；失败抛出 ApiError。 */
DeviceResult execute_strategy(database::MySqlDatabaseContext& db, const std::string& path,
                              const Json& body, const Principal& actor,
                              const core::CallContext& ctx);
}  // namespace ems::web
