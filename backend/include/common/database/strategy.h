#pragma once
#include <common/database/i_database.h>

#include <optional>
#include <vector>

namespace ems::database {
struct StrategyRow {
    std::int64_t id{0};
    std::string station_id, domain_id, settings_json{"{}"}, runtime_json{"{}"};
};

struct StrategyRequestRow {
    std::int64_t id{0};
    std::string request_id, actor_id, payload_hash;
};

class IStrategyRepository {
   public:
    virtual ~IStrategyRepository() = default;

    /** @brief 站根加锁后按固定顺序读取调度域。
     * @param[in,out] tx 公共事务。 @param[in] station 站根 ID。
     * @param[in] lock 是否锁定运行状态。 @param[in] ctx 期限。
     * @return 调度域列表或错误。 */
    virtual core::Result<std::vector<StrategyRow>> list(ITransaction& tx,
                                                        const std::string& station, bool lock,
                                                        const core::CallContext& ctx) = 0;

    /** @brief 原地写入配置和运行数据。
     * @param[in,out] tx 公共事务。 @param[in] row 已锁定或新增的域。
     * @param[in] ctx 期限。 @return 写入结果，调用方提交。 */
    virtual core::Status save(ITransaction& tx, const StrategyRow& row,
                              const core::CallContext& ctx) = 0;

    /** @brief 查询请求身份。
     * @param[in,out] tx 公共事务。 @param[in] id 请求 ID。
     * @param[in] ctx 期限。 @return 可空记录或错误。 */
    virtual core::Result<std::optional<StrategyRequestRow>> find(ITransaction& tx,
                                                                 const std::string& id,
                                                                 const core::CallContext& ctx) = 0;

    /** @brief 登记请求，禁止覆盖。
     * @param[in,out] tx 公共事务。 @param[in] row 请求摘要。
     * @param[in] ctx 期限。 @return 操作结果。 */
    virtual core::Status remember(ITransaction& tx, const StrategyRequestRow& row,
                                  const core::CallContext& ctx) = 0;
};
}  // namespace ems::database
