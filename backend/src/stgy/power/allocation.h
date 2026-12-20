#pragma once
#include "power.h"

namespace ems::strategy::power {
/** @brief 合计单元功率区间。
 * @param[in] ranges 各单元区间。
 * @return 合计区间。
 */
Range sum(const std::vector<Range>& ranges);

/** @brief 在可达区间内分配目标，可选按 SOC 顺序优先充放电。
 * @param[in] ranges 各单元区间。
 * @param[in] values 实测功率。
 * @param[in] target 总目标。
 * @param[in] balance 启用均衡时借用的采样，空指针表示按余量分配。
 * @return 各单元遥调值。
 */
std::vector<double> distribute(const std::vector<Range>& ranges, std::vector<double> values,
                               double target, const Input* balance = nullptr);

}  // namespace ems::strategy::power
