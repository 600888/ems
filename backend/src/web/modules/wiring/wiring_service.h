#pragma once
#include "web/modules/device/application/device_service.h"
#include "web/modules/identity/application/authorization_service.h"

namespace ems::web {
/** @brief 执行整站共享图纸操作，业务写入与审计在同一事务中提交。
 * @param[in,out] auth 身份服务及其共享数据库上下文。
 * @param[in] path 已注册的接线图路径。
 * @param[in] body 请求对象。
 * @param[in] actor 当前主体。
 * @param[in] ctx 请求期限与跟踪 ID。
 * @return 业务响应，失败抛 ApiError。
 */
DeviceResult execute_wiring(AuthorizationService& auth, const std::string& path, const Json& body,
                            const Principal& actor, const core::CallContext& ctx);
}  // namespace ems::web
