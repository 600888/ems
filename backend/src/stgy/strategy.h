#pragma once
#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace ems::strategy {
using Json = nlohmann::json;
using Millis = std::int64_t;

struct Unit {
    std::string id, p_point, q_point;
    double actual{}, reactive{}, soc{}, low{}, high{}, q_low{}, q_high{}, kva{}, ramp{};
    double capacity{1};
};

struct Solar {
    std::string point;
    double upper{}, limit{}, minimum{}, maximum{}, step{};
};

struct Input {
    double grid{}, energy{}, import_max{}, pv_rise{}, pv_drop{};
    Millis time{}, energy_time{};
    std::vector<Unit> units;
    Solar solar;
    std::map<std::string, double> loads;
};

struct Setpoint {
    std::string point;
    double value;
};

/** @brief 生成无接管、无采样的初始域。
 * @param[in] id 调度域标识。 @return 初始状态。 */
Json initial(const std::string& id);

/** @brief 检查完整分项的类型、范围和关联关系。
 * @param[in] section 分项。 @param[in] value 参数。
 * @param[in] state 当前域。 @throws std::invalid_argument 参数不合法。 */
void validate(const std::string& section, const Json& value, const Json& state);

/** @brief 撤销到期手动任务，清除失效远端意图。
 * @param[in,out] state 域状态。 @param[in] now UTC 毫秒。 */
void expire(Json& state, Millis now);

/** @brief 按当前站端时钟更新远端授权与就绪状态。
 * @param[in,out] state 域状态。 @param[in] now UTC 毫秒。 */
void refresh(Json& state, Millis now);

/** @brief 处理经授权的北向心跳或目标，只有接管后接受新目标。
 * @param[in,out] state 域状态。 @param[in] body 业务参数。
 * @param[in] actor 调用方身份。 @param[in] now UTC 毫秒。
 * @throws std::invalid_argument 不满足绑定、期限或目标约束。 */
void receive(Json& state, const Json& body, const std::string& actor, Millis now);

/** @brief 确认接管及手动设定。
 * @param[in,out] state 域状态。 @param[in] body 业务参数。
 * @param[in] actor 主体。 @param[in] now UTC 毫秒。
 * @throws std::invalid_argument 未就绪或越限。 */
void control(Json& state, const Json& body, const std::string& actor, Millis now);

/** @brief 计算站级保护、可达区间及单机设定。
 * @param[in,out] state 含窗口、状态与曲线的域。 @param[in] input 已核验的工程值。
 * @param[in] now 当前 UTC 毫秒。 @return 通过约束的遥调候选。 */
std::vector<Setpoint> advance(Json& state, const Input& input, Millis now);

/** @brief 读取指定时刻计划值。
 * @param[in] periods 按时间排列的时段。 @param[in] minutes 站端当日分钟。
 * @param[in] linear 是否线性。 @return 目标或缺段空值。 */
Json plan_value(const Json& periods, double minutes, bool linear);

/** @brief 检查输入条件。
 * @param[in] condition 是否满足。 @param[in] reason 稳定错误码。
 * @throws std::invalid_argument 条件不满足。 */
void check(bool condition, const char* reason);
}  // namespace ems::strategy
