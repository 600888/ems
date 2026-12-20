#pragma once

#include <rtdb/model/runtime_catalog.h>

#include <functional>
#include <map>
#include <memory>
#include <string>

#include "web/transport/json.h"

namespace ems::database {
struct DeviceConfigRecords;
}

namespace ems::web {

/// 首页与设备监视共用同一运行目录，候选点只在站根配置计数变化时重建。
struct MonitorCatalog {
    std::shared_ptr<const rtdb::RuntimeCatalog> runtime;

    struct Match {
        std::string point_id;
        bool reverse{false};
        bool ambiguous{false};
    };

    std::map<std::string, Match> automatic;

    /**
     * @brief 从当前设备树构建运行目录和首页遥测索引，目录不合法时抛出 ApiError。
     * @param[in] records 站根共享锁下读取的设备与四遥配置，不保留对原始行的引用。
     */
    explicit MonitorCatalog(const database::DeviceConfigRecords& records);
};

/**
 * @brief 解析首页指标来源，按点去重读取，统一功率方向和工程单位。
 * @param[in] catalog 已验证整站访问权限的当前运行目录。
 * @param[in] bindings 首页手动指定的设备、遥测点及反向设置。
 * @param[in] sample 读取单个已启用遥测的质量和样本，读取故障按 Web 接口错误传播。
 * @return 按指标名索引的读数、质量及历史查询来源，非法绑定结构抛出 ApiError。
 */
Json dashboard_metrics(const MonitorCatalog& catalog, const Json& bindings,
                       const std::function<Json(const rtdb::RuntimePoint&)>& sample);
}  // namespace ems::web
