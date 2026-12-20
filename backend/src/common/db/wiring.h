#pragma once
#include <common/database/wiring.h>

#include <array>
#include <tuple>

#include "configuration/orm_device_config_repository.h"

namespace ems::database {
/** @brief 映射图纸正文。 @return Web 库表名。 */
constexpr std::string_view get_alias_struct_name(WiringRow*) { return "ems_web`.`wiring_diagram"; }

/** @brief 映射图纸摘要。 @return Web 库表名。 */
constexpr std::string_view get_alias_struct_name(WiringSummary*) {
    return "ems_web`.`wiring_diagram";
}

YLT_REFL(WiringRow, station_device_id, drawing_id, name, document, created_by, updated_by,
         created_at, updated_at)
YLT_REFL(WiringSummary, drawing_id, name, updated_at)
inline const auto wiring_key = ormpp::add_conflict_key_field(
    ylt::reflection::type_string<WiringRow>(), "station_device_id,drawing_id");

namespace detail {
template <class Driver>
class OrmWiringRepository final : public IWiringRepository {
    using Acquire = typename OrmDeviceConfigRepository<Driver>::Acquire;
    using Invalidate = typename OrmDeviceConfigRepository<Driver>::Invalidate;
    using Failure = typename CheckedConfigurationSession<Driver>::Failure;
    Acquire acquire_;
    Invalidate invalidate_;
    Failure failure_;
    bool mysql_;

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
                                    "wiring operation");
        }
    }

    /** @brief 按字符分段读取正文，避免 MySQL ORM 的 64 KiB 字符串结果缓冲区截断。
     * @param[in,out] db 已持有站根锁的受检连接。
     * @param[in] station 当前站根 ID。
     * @param[in] id 查询 ID，批量时为上一批末尾 ID。
     * @param[in] batch 是否读取清空时的一批图纸。
     * @param[in] lock 是否锁定行。
     * @return 按图纸 ID 排序的完整记录，数据库错误交由 run 转换。
     */
    std::vector<WiringRow> read_rows(CheckedConfigurationSession<Driver>& db,
                                     const std::string& station, const std::string& id, bool batch,
                                     bool lock) {
        using Text = std::string;
        using Part = std::tuple<Text, Text, Text, Text, Text, Text, Text, Text, std::int64_t>;
        constexpr std::int64_t width = 16000;  // utf8mb4 最多 64000 字节
        const Text document = mysql_ ? "CAST(document AS CHAR CHARACTER SET utf8mb4)" : "document";
        const Text length = mysql_ ? "CHAR_LENGTH" : "LENGTH";
        const Text from =
            " FROM `ems_web`.`wiring_diagram` WHERE station_device_id=? AND drawing_id";
        const Text where = batch ? ">? ORDER BY drawing_id LIMIT 8" : "=?";
        auto parts = db.template query_s<Part>(
            "SELECT station_device_id,drawing_id,name,SUBSTR(" + document + ",1," +
                std::to_string(width) + "),created_by,updated_by,created_at,updated_at," + length +
                "(" + document + ")" + from + where + (mysql_ && lock ? " FOR UPDATE" : ""),
            station, id);
        std::vector<WiringRow> result;
        for (auto& [root, key, name, content, creator, editor, created, updated, chars] : parts) {
            for (auto start = width + 1; start <= chars; start += width) {
                auto next = db.template query_s<std::tuple<Text>>(
                    "SELECT SUBSTR(" + document + ",?," + std::to_string(width) + ")" + from + "=?",
                    start, station, key);
                content += std::get<0>(next.at(0));
            }

            result.push_back(
                {root, key, name, std::move(content), creator, editor, created, updated});
        }

        return result;
    }

   public:
    /** @brief 注入事务池操作。
     * @param[in] acquire 借用函数。 @param[in] invalidate 失效函数。
     * @param[in] failure 错误映射。 @param[in] mysql 驱动是否支持行锁。 */
    OrmWiringRepository(Acquire acquire, Invalidate invalidate, Failure failure, bool mysql = true)
        : acquire_(std::move(acquire)),
          invalidate_(std::move(invalidate)),
          failure_(std::move(failure)),
          mysql_(mysql) {}

    /** @copydoc IWiringRepository::list */
    core::Result<WiringPage> list(ITransaction& tx, const std::string& station, std::size_t offset,
                                  std::size_t limit, const core::CallContext& ctx) override {
        return run<WiringPage>(tx, ctx, [&](auto& db) -> WiringPage {
            WiringPage page;
            auto count = db.template query_s<std::tuple<std::int64_t>>(
                "SELECT COUNT(*) FROM `ems_web`.`wiring_diagram` WHERE station_device_id=?",
                station);
            page.total = std::get<0>(count.at(0));
            page.items = db.template query_s<WiringSummary>(
                "station_device_id=? ORDER BY updated_at DESC,drawing_id LIMIT " +
                    std::to_string(limit) + " OFFSET " + std::to_string(offset),
                station);
            return page;
        });
    }

    /** @copydoc IWiringRepository::find */
    core::Result<std::optional<WiringRow>> find(ITransaction& tx, const std::string& station,
                                                const std::string& id, bool lock,
                                                const core::CallContext& ctx) override {
        return run<std::optional<WiringRow>>(tx, ctx, [&](auto& db) -> std::optional<WiringRow> {
            auto rows = read_rows(db, station, id, false, lock);
            if (rows.empty()) return std::nullopt;

            return std::move(rows.front());
        });
    }

    /** @copydoc IWiringRepository::save */
    core::Result<bool> save(ITransaction& tx, const WiringRow& row, bool create,
                            const core::CallContext& ctx) override {
        return run<bool>(tx, ctx, [&](auto& db) {
            // 调用方已锁站根，唯一键同时保护站外直接写入的竞态。
            auto same = db.template query_s<WiringSummary>(
                "station_device_id=? AND name=? AND drawing_id<>? LIMIT 1", row.station_device_id,
                row.name, row.drawing_id);
            if (!same.empty()) return false;

            db.write(row, create ? RecordWriteMode::Insert : RecordWriteMode::Update);
            return true;
        });
    }

    /** @copydoc IWiringRepository::erase */
    core::Result<core::Unit> erase(ITransaction& tx, const std::string& station,
                                   const std::string& id, const core::CallContext& ctx) override {
        return run<core::Unit>(tx, ctx, [&](auto& db) -> core::Unit {
            db.template delete_records_s<WiringRow>("station_device_id=? AND drawing_id=?", station,
                                                    id);
            return {};
        });
    }

    /** @copydoc IWiringRepository::references */
    core::Result<std::vector<WiringReference>> references(ITransaction& tx, WiringSource source,
                                                          const std::set<std::string>& ids,
                                                          const core::CallContext& ctx) override {
        return run<
            std::vector<WiringReference>>(tx, ctx, [&](auto& db) -> std::vector<WiringReference> {
            std::string sql;
            switch (source) {
                case WiringSource::Device:
                    sql =
                        "SELECT device_id,parent_device_id,node_kind,enabled FROM cfg_device WHERE "
                        "device_id";
                    break;
                case WiringSource::Yc:
                    sql =
                        "SELECT point_id,owner_device_id,unit,enabled FROM cfg_point_yc WHERE "
                        "point_id";
                    break;
                case WiringSource::Yx:
                    sql =
                        "SELECT point_id,owner_device_id,unit,enabled FROM cfg_point_yx WHERE "
                        "point_id";
                    break;
            }

            std::vector<WiringReference> result;
            auto it = ids.begin();
            while (it != ids.end()) {
                std::array<std::string, 32> batch{};
                for (auto& key : batch)
                    if (it != ids.end()) key = *it++;

                auto rows = std::apply(
                    [&](const auto&... keys) {
                        return db.template query_s<
                            std::tuple<std::string, std::string, std::string, int>>(
                            sql +
                                " IN "
                                "(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                            keys...);
                    },
                    batch);
                for (auto& [id, parent, info, enabled] : rows)
                    if (!id.empty()) result.push_back({id, parent, info, enabled != 0});
            }

            return result;
        });
    }

    /** @copydoc IWiringRepository::lock_batch */
    core::Result<std::vector<WiringRow>> lock_batch(ITransaction& tx, const std::string& station,
                                                    const std::string& after,
                                                    const core::CallContext& ctx) override {
        return run<std::vector<WiringRow>>(tx, ctx, [&](auto& db) -> std::vector<WiringRow> {
            return read_rows(db, station, after, true, true);
        });
    }
};
}  // namespace detail
}  // namespace ems::database
