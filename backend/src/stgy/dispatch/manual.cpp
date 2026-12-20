#include <algorithm>
#include <cmath>
#include <ctime>

#include "dispatch.h"

namespace ems::strategy {
void validate_manual(const Json& v, const Json& s) {
    check(has(s.at("channels").at("manual"), v.at("scope")) &&
              v.at("minutes").is_number_integer() && v.at("minutes") > 0 && v.at("minutes") <= 1440,
          "invalid_manual_duration");
    check(v.at("direction") == "idle"
              ? v.at("power") == 0
              : ((v.at("direction") == "charge" || v.at("direction") == "discharge") &&
                 v.at("power") > 0),
          "invalid_manual_power");
}

Intent manual_intent(Json& s) {
    auto& c = s["settings"];

    Intent result;
    auto& m = c.at("manual");
    result.scope = m.at("scope").get<std::string>();
    result.active = m.at("power").get<double>() * (m.at("direction") == "charge" ? -1 : 1);

    return result;
}
}  // namespace ems::strategy
