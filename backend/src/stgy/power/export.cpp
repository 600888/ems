#include <algorithm>
#include <cmath>

#include "power.h"

namespace ems::strategy::power {
void validate_export(const Json& v, const Json& s) {
    check((v.at("mode") == "zero" || v.at("mode") == "limited") && v.at("allowed") >= 0 &&
              v.at("margin") >= 0 && v.at("hysteresis") >= 0 && v.at("stable") >= 0 &&
              v.at("interval") > 0 && v.at("timeout") >= v.at("interval") &&
              v.at("timeout") <= 3600,
          "invalid_export");
    check(v.at("pv") == false || s.value("pvCapable", false), "pv_control_unavailable");
}

double export_limit(Json& s, const Input& in, double actual, Millis now) {
    auto& e = s["settings"]["export"];
    double upper = inf;
    if (e["enabled"] == true) {
        double floor = e.at("margin").get<double>() -
                       (e.at("mode") == "limited" ? e.at("allowed").get<double>() : 0.);
        upper = actual + in.grid - floor - in.pv_rise;

        if (in.grid < floor) {
            s["hold"] = {{"upper", upper}, {"since", now}};
            s["status"] = "并网点低于防逆流阈值";
        }

        if (s.count("hold")) {
            auto& h = s["hold"];
            if (in.grid < floor + e.at("hysteresis").get<double>()) h["since"] = now;

            if (now - h.at("since").get<Millis>() >= 1000 * e.at("stable").get<double>())
                s.erase("hold");
            else
                upper = std::min(upper, h.at("upper").get<double>());
        }
    }

    return upper;
}

void curtail(Json& s, const Solar& pv, double gap, std::vector<Setpoint>& outputs) {
    auto& e = s["settings"]["export"];
    // 限发只使用已核验的限值回读，候选限值不能放宽本轮储能保护。

    if (e["enabled"] == true && e["pv"] == true && !pv.point.empty()) {
        double next = pv.limit;
        if (gap > 0) {
            if (!s.count("originalLimit")) s["originalLimit"] = pv.limit;
            next = std::max(pv.limit - pv.step, std::min(pv.limit, pv.upper - gap));
        } else if (s.count("originalLimit") && !s.count("hold")) {
            double room = std::max(0., -gap - e.at("hysteresis").get<double>());
            next =
                std::min(pv.limit + std::min(room, pv.step), s.at("originalLimit").get<double>());
            if (pv.limit >= s.at("originalLimit")) s.erase("originalLimit");
        }

        next = std::clamp(next, pv.minimum, pv.maximum);

        if (std::abs(next - pv.limit) > s.value("deadband", 0.01))
            outputs.push_back({pv.point, next});
    }
}
}  // namespace ems::strategy::power
