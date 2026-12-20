#include <algorithm>
#include <cmath>

#include "power.h"
#include "stgy/dispatch/dispatch.h"

namespace ems::strategy::power {
void validate_demand(const Json& v, const Json& s) {
    double window = v.at("window"), limit = v.at("limit");
    check(has(s.at("channels").at("demand"), v.at("meter")) && v.at("window").is_number_integer() &&
              window >= 1 && window <= 1440 && 1440 % int(window) == 0 && limit > 0 &&
              v.at("lead") >= 0 && v.at("lead") < window * 60 && v.at("margin") >= 0 &&
              v.at("margin") < limit * window / 60 &&
              (!v.at("instant").get<bool>() || v.at("cap") > 0),
          "invalid_demand");
}

double demand(Json& s, const Input& in, Millis now, Millis localTime) {
    auto& d = s["settings"]["demand"];
    s["budget"] = nullptr;
    if (d["enabled"] != true) return inf;

    auto minutes = d.at("window").get<Millis>();
    auto length = minutes * 60000;
    auto start = now - localTime % length;
    auto& w = s["window"];
    double limit = d.at("limit"), lead = d.at("lead"), remaining = (start + length - now) / 1000.0;
    double instant = d.at("instant") == true ? d.at("cap").get<double>() : inf;
    // 只有窗口边界之后的首个有效读数可作为基线，首段误差按购电上界保守计入。
    if (!w.is_object() || w.at("start") != start || w.at("length") != length) {
        if (in.energy_time >= start && in.energy_time - start <= s.value("freshMs", 3000)) {
            w = {{"start", start},
                 {"length", length},
                 {"meter", in.energy},
                 {"last", in.energy},
                 {"lastTime", in.energy_time},
                 {"initial", in.import_max * (in.energy_time - start) / 3600000.0}};
        } else
            w = nullptr;
    }

    if (!w.is_object() || in.energy < w.at("last") || in.energy_time < w.at("lastTime")) {
        w = nullptr;
        s["status"] = "需量窗口不完整，使用瞬时上限";
        check(std::isfinite(instant), "demand_window_missing");
        return instant;
    }

    w["last"] = in.energy;
    w["lastTime"] = in.energy_time;
    double used = in.energy - w.at("meter").get<double>() + w.at("initial").get<double>();
    double lag = in.import_max * (lead + (now - in.energy_time) / 1000.0) / 3600;
    double budget = limit * minutes / 60 - used - lag - d.at("margin").get<double>();
    s["budget"] = {{"used", used},
                   {"lag", lag},
                   {"remainingSeconds", int(std::ceil(remaining))},
                   {"window", minutes}};
    if (budget < 0 || remaining <= lead) s["status"] = "需量预算耗尽或调节时间不足";
    double effective = std::max(s.value("cycleMs", 1000) / 1000.0, remaining - lead);
    return std::min(instant, std::max(0., budget * 3600 / effective));
}

}  // namespace ems::strategy::power
