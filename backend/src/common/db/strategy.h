#pragma once
#include <common/database/strategy.h>

#include "configuration/orm_device_config_repository.h"

namespace ems::database {
/** @brief 配置映射。 @return 调度域表名。 */
constexpr std::string_view get_alias_struct_name(StrategyRow*) { return "cfg_strategy"; }

/** @brief 请求映射。 @return 幂等表名。 */
constexpr std::string_view get_alias_struct_name(StrategyRequestRow*) {
    return "ops_strategy_request";
}

YLT_REFL(StrategyRow, id, station_id, domain_id, settings_json, runtime_json)
YLT_REFL(StrategyRequestRow, id, request_id, actor_id, payload_hash)
inline const auto strategy_auto =
    ormpp::add_auto_key_field(ylt::reflection::type_string<StrategyRow>(), "id");
inline const auto strategy_key =
    ormpp::add_conflict_key_field(ylt::reflection::type_string<StrategyRow>(), "id");
inline const auto strategy_request_auto =
    ormpp::add_auto_key_field(ylt::reflection::type_string<StrategyRequestRow>(), "id");

namespace detail {
template <class Driver>
class OrmStrategyRepository final : public IStrategyRepository {
    using Acquire = typename OrmDeviceConfigRepository<Driver>::Acquire;
    using Invalidate = typename OrmDeviceConfigRepository<Driver>::Invalidate;
    using Failure = typename CheckedConfigurationSession<Driver>::Failure;
    Acquire acquire_;
    Invalidate invalidate_;
    Failure failure_;
    bool locks_;

    /** @brief 在公共连接执行受检操作。
     * @param[in,out] tx 事务。 @param[in] ctx 期限。 @param[in] op ORM 操作。
     * @return 操作结果；失败使事务失效。 */
    template <class T, class Op>
    core::Result<T> run(ITransaction& tx, const core::CallContext& ctx, Op op) {
        auto connection = acquire_(tx, ctx);
        if (!core::is_ok(connection)) return core::error_of(connection);

        CheckedConfigurationSession<Driver> db(*core::value_of(connection), ctx, failure_);
        try {
            return op(db);
        } catch (const core::Error& error) {
            invalidate_(tx);
            return error;
        } catch (...) {
            invalidate_(tx);
            return core::make_error(core::ErrorCode::Internal, core::WriteEffect::NotApplied,
                                    "strategy operation");
        }
    }

   public:
    /** @brief 注入事务池操作。
     * @param[in] acquire 借用函数。 @param[in] invalidate 失效函数。
     * @param[in] failure 错误映射。 @param[in] locks 驱动是否支持行锁。 */
    OrmStrategyRepository(Acquire acquire, Invalidate invalidate, Failure failure,
                          bool locks = true)
        : acquire_(std::move(acquire)),
          invalidate_(std::move(invalidate)),
          failure_(std::move(failure)),
          locks_(locks) {}

    /** @copydoc IStrategyRepository::list */
    core::Result<std::vector<StrategyRow>> list(ITransaction& tx, const std::string& station,
                                                bool lock, const core::CallContext& ctx) override {
        return run<std::vector<StrategyRow>>(tx, ctx, [&](auto& db) {
            return db.template query_s<StrategyRow>(
                std::string("station_id=? ORDER BY id") + (locks_ && lock ? " FOR UPDATE" : ""),
                station);
        });
    }

    /** @copydoc IStrategyRepository::save */
    core::Status save(ITransaction& tx, const StrategyRow& row,
                      const core::CallContext& ctx) override {
        return run<core::Unit>(tx, ctx, [&](auto& db) {
            db.write(row, row.id ? RecordWriteMode::Update : RecordWriteMode::Insert);
            return core::Unit{};
        });
    }

    /** @copydoc IStrategyRepository::find */
    core::Result<std::optional<StrategyRequestRow>> find(ITransaction& tx, const std::string& id,
                                                         const core::CallContext& ctx) override {
        return run<std::optional<StrategyRequestRow>>(
            tx, ctx, [&](auto& db) -> std::optional<StrategyRequestRow> {
                auto rows = db.template query_s<StrategyRequestRow>(
                    std::string("request_id=?") + (locks_ ? " FOR UPDATE" : ""), id);
                if (rows.empty()) return std::nullopt;

                return rows.front();
            });
    }

    /** @copydoc IStrategyRepository::remember */
    core::Status remember(ITransaction& tx, const StrategyRequestRow& row,
                          const core::CallContext& ctx) override {
        return run<core::Unit>(tx, ctx, [&](auto& db) {
            db.write(row, RecordWriteMode::Insert);
            return core::Unit{};
        });
    }
};
}  // namespace detail
}  // namespace ems::database
