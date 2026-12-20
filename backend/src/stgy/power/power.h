#pragma once
#include <limits>

#include "stgy/strategy.h"

namespace ems::strategy::power {
constexpr double inf = std::numeric_limits<double>::infinity();

struct Range {
    double low{}, high{};
};

/** @brief 补齐新旧调度域的功率配置及空测量。
 * @param[in,out] s 调度域。
 */
void initialize(Json& s);

/** @brief 校验功率控制分项。
 * @param[in] k 分项。
 * @param[in] v 参数。
 * @param[in] s 调度域。
 * @throws std::invalid_argument 参数或绑定无效。
 */
void validate_section(const std::string& k, const Json& v, const Json& s);

/** @brief 校验需量控制。
 * @param[in] v 参数。
 * @param[in] s 调度域。
 * @throws std::invalid_argument 参数或绑定无效。
 */
void validate_demand(const Json& v, const Json& s);

/** @brief 校验防逆流。
 * @param[in] v 参数。
 * @param[in] s 调度域。
 * @throws std::invalid_argument 参数或绑定无效。
 */
void validate_export(const Json& v, const Json& s);

/** @brief 校验并网功率。
 * @param[in] v 参数。
 * @param[in] s 调度域。
 * @throws std::invalid_argument 参数或绑定无效。
 */
void validate_limits(const Json& v, const Json& s);

/** @brief 校验变压器保护。
 * @param[in] v 参数。
 * @param[in] s 调度域。
 * @throws std::invalid_argument 参数或绑定无效。
 */
void validate_overload(const Json& v, const Json& s);

/** @brief 校验备用电策略。
 * @param[in] v 参数。
 * @param[in] s 调度域。
 * @throws std::invalid_argument 参数或绑定无效。
 */
void validate_backup(const Json& v, const Json& s);

/** @brief 校验SOC 保护。
 * @param[in] k 分项。
 * @param[in] v 参数。
 * @param[in] s 调度域。
 * @throws std::invalid_argument 参数或绑定无效。
 */
void validate_soc(const std::string& k, const Json& v, const Json& s);

/** @brief 校验急停联锁。
 * @param[in] v 参数。
 * @param[in] s 调度域。
 * @throws std::invalid_argument 参数或绑定无效。
 */
void validate_di(const Json& v, const Json& s);

/** @brief 校验通信异常。
 * @param[in] k 分项。
 * @param[in] v 参数。
 * @param[in] s 调度域。
 * @throws std::invalid_argument 参数或绑定无效。
 */
void validate_loss(const std::string& k, const Json& v, const Json& s);

/** @brief 计算窗口剩余购电能力。
 * @param[in,out] s 调度域及窗口。
 * @param[in] in 采样。
 * @param[in] now UTC 毫秒。
 * @param[in] localTime 当日毫秒。
 * @return 购电上限，未启用时无限制。
 * @throws std::invalid_argument 无有效基线和备用上限。
 */
double demand(Json& s, const Input& in, Millis now, Millis localTime);

/** @brief 计算防逆流允许的储能出力。
 * @param[in,out] s 调度域及滞回状态。
 * @param[in] in 采样。
 * @param[in] actual 总有功。
 * @param[in] now UTC 毫秒。
 * @return 出力上限。
 */
double export_limit(Json& s, const Input& in, double actual, Millis now);

/** @brief 按防逆流余量限发或恢复光伏。
 * @param[in,out] s 调度域。
 * @param[in] pv 光伏回读。
 * @param[in] gap 上网缺口，负值为余量。
 * @param[in,out] outputs 遥调候选。
 */
void curtail(Json& s, const Solar& pv, double gap, std::vector<Setpoint>& outputs);

/** @brief 计算并网点购电和馈网上限。
 * @param[in] s 调度域。
 * @param[in] in 采样。
 * @param[in] actual 总有功。
 * @return 储能出力区间。
 * @throws std::invalid_argument 绑定失效。
 */
Range grid_bounds(const Json& s, const Input& in, double actual);

/** @brief 计算变压器负荷约束。
 * @param[in] s 调度域。
 * @param[in] in 采样。
 * @param[in] actual 总有功。
 * @return 储能出力下限。
 * @throws std::invalid_argument 监视电表失效。
 */
double overload(const Json& s, const Input& in, double actual);

/** @brief 计算单元保护及备电约束。
 * @param[in,out] s 调度域及保护状态。
 * @param[in] u 储能单元。
 * @param[in,out] r 单元硬限值。
 */
void protect_soc(Json& s, const Unit& u, Range& r);

/** @brief 计算备电补电需求。
 * @param[in,out] s 调度域及补电状态。
 * @param[in] desired 有功目标。
 * @return 修正后的目标。
 * @throws std::invalid_argument 缺少额定参数。
 */
double recharge(Json& s, double desired);

/** @brief 更新监视读数及有界历史。
 * @param[in,out] s 调度域。
 * @param[in] in 采样。
 * @param[in] actual 储能有功。
 */
void observe(Json& s, const Input& in, double actual);

/** @brief 输出前端可见读数并处理过期状态。
 * @param[in] s 调度域。
 * @param[in] now UTC 毫秒。
 * @return 功率监视数据。
 */
Json view(const Json& s, Millis now);

/** @brief 记录急停输入并执行接管闭锁。
 * @param[in,out] s 调度域。
 * @param[in] closed 触点闭合。
 * @param[in] time 采样时间。
 * @throws std::invalid_argument 接线不匹配。
 */
void interlock(Json& s, bool closed, Millis time);

/** @brief 更新通信计数并执行异常策略。
 * @param[in,out] s 调度域。
 * @param[in] now UTC 毫秒。
 * @param[in] actual 储能有功。
 * @param[in,out] requested 储能有功目标。
 * @throws std::invalid_argument 通信监视点缺失。
 */
void supervise(Json& s, Millis now, double actual, Json& requested);

/** @brief 将最新事件插入有界事件表。
 * @param[in,out] s 调度域。
 * @param[in] key 事件类型。
 * @param[in] time UTC 毫秒。
 * @param[in] object 对象。
 * @param[in] event 事件描述。
 * @param[in] action 处置方式。
 * @param[in] result 结果。
 */
void record(Json& s, const std::string& key, Millis time, const std::string& object,
            const std::string& event, const std::string& action, const std::string& result);

}  // namespace ems::strategy::power
