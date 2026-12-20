#pragma once
#include "stgy/strategy.h"

namespace ems::strategy {
struct Local {
    std::string day, clock;
    int weekday;
};

/** @brief 转换站端日期和时刻。
 * @param[in] s 调度域。
 * @param[in] now UTC 毫秒。
 * @return 站端时间。
 * @throws std::invalid_argument 时区不支持。
 */
Local local(const Json& s, Millis now);

/** @brief 检查计划起止日期。
 * @param[in] d 日期文本。
 * @return 日期是否有效。
 */
bool date_ok(const std::string& d);

/** @brief 判断计划是否在当天生效。
 * @param[in] p 计划参数。
 * @param[in] t 站端时间。
 * @return 当天是否生效。
 */
bool applies(const Json& p, const Local& t);

/** @brief 校验时段顺序及功率值。
 * @param[in] rows 时段列表。
 * @throws std::invalid_argument 时段冲突或越限。
 */
void periods(const Json& rows);

/** @brief 检查远端心跳。
 * @param[in] s 调度域。
 * @param[in] key 来源。
 * @param[in] id 通道。
 * @param[in] now UTC 毫秒。
 * @return 通道是否在线。
 */
bool live(const Json& s, const std::string& key, const Json& id, Millis now);

/** @brief 检查选项是否存在。
 * @param[in] options 可选项。
 * @param[in] key 选项值。
 * @return 是否存在。
 */
bool has(const Json& options, const Json& key);

/** @brief 校验计划配置。
 * @param[in] v 计划参数。
 * @throws std::invalid_argument 计划无效。
 */
void validate_plan(const Json& v);

/** @brief 校验手动控制配置。
 * @param[in] v 手动参数。
 * @param[in] s 调度域。
 * @throws std::invalid_argument 范围或时长无效。
 */
void validate_manual(const Json& v, const Json& s);

/** @brief 校验远端控制配置。
 * @param[in] k 来源。
 * @param[in] v 来源配置。
 * @param[in] s 调度域。
 * @throws std::invalid_argument 参数无效。
 */
void validate_remote(const std::string& k, const Json& v, const Json& s);

struct Intent {
    Json active = nullptr, reactive = nullptr;
    bool pcc = false;
    std::string scope = "all";
};

/** @brief 解析计划目标。
 * @param[in,out] s 调度域及执行状态。
 * @param[in] minute 站端当日分钟。
 * @return 调度目标与范围。
 */
Intent plan_intent(Json& s, double minute);

/** @brief 解析手动目标。
 * @param[in,out] s 调度域及执行状态。
 * @return 调度目标与范围。
 */
Intent manual_intent(Json& s);

/** @brief 解析远端目标。
 * @param[in,out] s 调度域及执行状态。
 * @param[in] minute 站端当日分钟。
 * @return 调度目标与范围。
 */
Intent remote_intent(Json& s, double minute);

/** @brief 解析已接管来源的调度目标。
 * @param[in,out] s 调度域及计划记录。
 * @param[in] minute 站端当日分钟。
 * @return 目标与控制范围。
 */
Intent resolve_intent(Json& s, double minute);

}  // namespace ems::strategy
