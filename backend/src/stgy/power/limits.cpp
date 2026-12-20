#include <algorithm>
#include <cmath>

#include "power.h"

namespace ems::strategy::power {
void validate_limits(const Json& v, const Json& s) {
    check(s.contains("binding") && s.at("binding").value("grid", "") == v.at("meter"),
          "power_meter_unbound");
    check(v.at("phase") == "total", "phase_control_unavailable");

    check((v.at("purchase") == "limited" || v.at("purchase") == "unlimited") &&
              (v.at("feed") == "limited" || v.at("feed") == "unlimited") &&
              (v.at("feedUnit") == "kW" || v.at("feedUnit") == "%") && v.at("purchaseMax") >= 0 &&
              (v.at("purchase") == "unlimited" || v.at("purchaseMax") > 0) &&
              v.at("feedMax") >= 0 && (v.at("feedUnit") == "kW" || v.at("feedMax") <= 100) &&
              v.at("externalKw") >= 0 && (!v.at("external").get<bool>() || v.at("externalKw") > 0),
          "invalid_power_limits");

    if (v.at("feed") == "limited" && v.at("feedUnit") == "%")
        check(s.at("power").at("ratedKw").is_number(), "rated_power_required");
}

Range grid_bounds(const Json& s, const Input& in, double actual) {
    const auto& v = s.at("settings").at("limits");
    Range r{-inf, inf};
    if (v.at("purchase") == "unlimited" && v.at("feed") == "unlimited") return r;

    validate_limits(v, s);

    if (v.at("purchase") == "limited")
        r.low = actual + in.grid + in.pv_drop - v.at("purchaseMax").get<double>();

    if (v.at("feed") == "limited") {
        double allowed = v.at("feedMax");
        if (v.at("feedUnit") == "%")
            allowed *= (s.at("power").at("ratedKw").get<double>() +
                        (v.at("external") == true ? v.at("externalKw").get<double>() : 0.)) /
                       100.;

        r.high = actual + in.grid - in.pv_rise + allowed;
    }

    return r;
}
}  // namespace ems::strategy::power
