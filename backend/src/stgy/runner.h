#pragma once
#include <common/database/mysql_database.h>

#include "bindings.h"

namespace ems::strategy {
struct Order {
    std::string id, point;
    double value;
    Millis revision, expires;
};

struct Plant {
    std::function<Input(database::ITransaction&, Json&, const Json&, Millis)> sample;
    std::function<std::string(database::ITransaction&, const Order&)> status;
    std::function<void(const Order&)> send;
};

/** @brief 在站根和调度域互斥保护下执行一轮，提交后才交接遥调。
 * @param[in,out] db 公共数据库。 @param[in] cfg 部署参数。
 * @param[in] owner 本次进程实例 ID。 @param[in] plant 现场适配器。
 * @param[in] now 计算时标。 @param[in] ctx 本轮预算。
 * @return 已交接的命令数。事务或通信失败抛异常，未核实的命令不重发。 */
std::size_t cycle(database::MySqlDatabaseContext& db, const Json& cfg, const std::string& owner,
                  const Plant& plant, Millis now, const core::CallContext& ctx);

/** @brief 生成进程、告警和命令的随机标识。 @return 32 位十六进制标识。 */
std::string unique_id();
}  // namespace ems::strategy
