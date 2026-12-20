#include <algorithm>
#include <cmath>

#include "power.h"

namespace ems::strategy::power {
void validate_backup(const Json& v, const Json& s) {
    check(v.at("trigger") >= 0 && v.at("trigger") < v.at("reserve") && v.at("reserve") <= 100 &&
              v.at("power") > 0 && v.at("priority") >= 0 && v.at("priority") <= 1,
          "invalid_backup");

    if (v.at("enabled") == true) {
        check(v.at("reserve") <= s.at("settings").at("socGrid").at("max"), "invalid_backup");

        if (v.at("priority") > 0)
            check(s.at("power").at("ratedKw").is_number(), "rated_power_required");
    }
}

double recharge(Json& s, double desired) {
    const auto& b = s.at("settings").at("backup");
    if (b.at("enabled") == true) {
        validate_backup(b, s);
        bool active = s.at("soc") <= b.at("trigger") ||
                      (s.value("charging", false) && s.at("soc") < b.at("reserve"));
        s["charging"] = active;

        if (active) {
            double kw = b.at("power");
            if (b.at("priority") > 0)
                kw = std::min(
                    kw, b.at("priority").get<double>() * s.at("power").at("ratedKw").get<double>());

            desired = std::min(desired, -kw);
        }
    }

    if (s.value("lowRecharge", false))
        desired = std::min(desired, -s.at("binding").at("soc_recharge_kw").get<double>());

    return desired;
}
}  // namespace ems::strategy::power
