#pragma once
#include <common/database/configuration/i_device_config_repository.h>

#include <functional>

#include "strategy.h"

namespace ems::strategy {
using Reader = std::function<Json(const std::string&, const std::string&)>;

/** @brief 检查站级部署配置，拒绝跨域复用和未验收的输出。
 * @param[in] cfg 部署文件。 @throws std::invalid_argument 参数非法。 */
void validate_site(const Json& cfg);

/** @brief 绑定通道、计量和遥调身份，不向前端公开授权主体。
 * @param[in,out] state 策略域。 @param[in] domain 部署配置。 */
void bind_domain(Json& state, const Json& domain);

/** @brief 从已加载的同一工程目录采样并构造动态功率区间。
 * @param[in,out] state 域状态。 @param[in] d 绑定。 @param[in] records 工程目录。
 * @param[in] read 权威实时样本读取器。 @param[in] now UTC 毫秒。
 * @return 已验证输入。失败抛出异常，不使用上次有效值。 */
Input sample(Json& state, const Json& d, const database::DeviceConfigRecords& records,
             const Reader& read, Millis now);
}  // namespace ems::strategy
