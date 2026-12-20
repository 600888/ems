#include "allocation.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ems::strategy::power {
Range sum(const std::vector<Range>& ranges) {
    Range result;
    for (auto r : ranges) {
        result.low += r.low;
        result.high += r.high;
    }

    return result;
}

// 各机从实测出发，按同方向剩余能力等比例分摊。
std::vector<double> distribute(const std::vector<Range>& ranges, std::vector<double> values,
                               double target, const Input* balance) {
    double total = 0;
    for (std::size_t i = 0; i < values.size(); i++) {
        values[i] = std::clamp(values[i], ranges[i].low, ranges[i].high);
        total += values[i];
    }

    auto limits = sum(ranges);
    double delta = std::clamp(target, limits.low, limits.high) - total;
    if (balance && std::abs(delta) > 1e-6) {
        std::vector<size_t> order(values.size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return delta > 0 ? balance->units[a].soc > balance->units[b].soc
                             : balance->units[a].soc < balance->units[b].soc;
        });

        for (auto i : order) {
            double step = std::clamp(delta, ranges[i].low - values[i], ranges[i].high - values[i]);
            values[i] += step;
            delta -= step;
        }

        return values;
    }

    double capacity = delta > 0 ? limits.high - total : total - limits.low;
    if (capacity > 0)
        for (std::size_t i = 0; i < values.size(); i++) {
            double free = delta > 0 ? ranges[i].high - values[i] : values[i] - ranges[i].low;
            values[i] += delta * free / capacity;
        }

    return values;
}

}  // namespace ems::strategy::power
