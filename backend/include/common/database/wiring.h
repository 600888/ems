#pragma once
#include <common/database/i_database.h>

#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ems::database {
struct WiringRow {
    std::string station_device_id, drawing_id, name, document, created_by, updated_by, created_at,
        updated_at;
};

struct WiringSummary {
    std::string drawing_id, name, updated_at;
};

struct WiringPage {
    std::vector<WiringSummary> items;
    std::int64_t total{};
};
enum class WiringSource { Device, Yc, Yx };

struct WiringReference {
    std::string id, parent, info;  ///< 设备的父节点和种类，或点位的归属和单位。
    bool enabled;
};

class IWiringRepository {
   public:
    virtual ~IWiringRepository() = default;

    /** @brief 查询站内摘要和总数。
     * @param[in,out] tx 活动事务。
     * @param[in] station 站根 ID。
     * @param[in] offset 起始偏移。
     * @param[in] limit 页大小。
     * @param[in] ctx 调用期限。
     * @return 查询结果，失败返回公共数据库错误。
     */
    virtual core::Result<WiringPage> list(ITransaction& tx, const std::string& station,
                                          std::size_t offset, std::size_t limit,
                                          const core::CallContext& ctx) = 0;

    /** @brief 按站和图纸 ID 查询，缺失返回空值。
     * @param[in,out] tx 活动事务。
     * @param[in] station 站根 ID。
     * @param[in] id 图纸 ID。
     * @param[in] lock 是否加写锁。
     * @param[in] ctx 调用期限。
     * @return 查询结果，失败返回公共数据库错误。
     */
    virtual core::Result<std::optional<WiringRow>> find(ITransaction& tx,
                                                        const std::string& station,
                                                        const std::string& id, bool lock,
                                                        const core::CallContext& ctx) = 0;

    /** @brief 写入完整图纸，更新时调用方须先锁行。
     * @param[in,out] tx 活动事务。
     * @param[in] row 完整图纸。
     * @param[in] create 是否新增。
     * @param[in] ctx 调用期限。
     * @return 写入成功返回 true，站内重名返回 false，失败返回公共数据库错误。
     */
    virtual core::Result<bool> save(ITransaction& tx, const WiringRow& row, bool create,
                                    const core::CallContext& ctx) = 0;

    /** @brief 删除已锁定的图纸。
     * @param[in,out] tx 活动事务。
     * @param[in] station 站根 ID。
     * @param[in] id 图纸 ID。
     * @param[in] ctx 调用期限。
     * @return 操作状态，失败返回公共数据库错误。
     */
    virtual core::Result<core::Unit> erase(ITransaction& tx, const std::string& station,
                                           const std::string& id, const core::CallContext& ctx) = 0;

    /** @brief 批量读取设备父链或遥测、遥信定义。
     * @param[in,out] tx 活动事务。
     * @param[in] source 指定工程表。
     * @param[in] ids 稳定 ID 集合。
     * @param[in] ctx 调用期限。
     * @return 查询结果，失败返回公共数据库错误。
     */
    virtual core::Result<std::vector<WiringReference>> references(ITransaction& tx,
                                                                  WiringSource source,
                                                                  const std::set<std::string>& ids,
                                                                  const core::CallContext& ctx) = 0;

    /** @brief 按 ID 游标锁定一小批整站清空涉及的图纸。
     * @param[in,out] tx 活动事务。
     * @param[in] station 站根 ID。
     * @param[in] after 上批最后一个图纸 ID，首批传空串。
     * @param[in] ctx 调用期限。
     * @return 查询结果，失败返回公共数据库错误。
     */
    virtual core::Result<std::vector<WiringRow>> lock_batch(ITransaction& tx,
                                                            const std::string& station,
                                                            const std::string& after,
                                                            const core::CallContext& ctx) = 0;
};
}  // namespace ems::database
