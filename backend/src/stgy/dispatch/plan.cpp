#include <algorithm>
#include <cmath>
#include <ctime>

#include "dispatch.h"

namespace ems::strategy {
Json plan_value(const Json& rows, double minute, bool linear) {
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& p = rows.at(i);
        double from = p.at("start"), to = p.at("end"), power = p.at("power");
        if (minute < from || minute >= to) continue;

        if (linear && i + 1 < rows.size() && rows.at(i + 1).at("start") == to)
            power +=
                (rows.at(i + 1).at("power").get<double>() - power) * (minute - from) / (to - from);

        return power;
    }

    return nullptr;
}

Local local(const Json& s, Millis now) {
    auto zone = s.at("zone").get<std::string>();
    check(zone == "Asia/Shanghai" || zone == "UTC" || zone == "Etc/UTC",
          "unsupported_strategy_zone");
    std::time_t t = now / 1000 + (zone == "Asia/Shanghai" ? 28800 : 0);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char day[11]{}, clock[9]{};
    std::strftime(day, sizeof day, "%Y-%m-%d", &tm);
    std::strftime(clock, sizeof clock, "%H:%M:%S", &tm);
    return {day, clock, tm.tm_wday};
}

bool date_ok(const std::string& d) {
    if (d.size() != 10 || d[4] != '-' || d[7] != '-' ||
        d.find_first_not_of("-0123456789") != std::string::npos ||
        std::count(d.begin(), d.end(), '-') != 2)
        return false;

    int y = std::stoi(d.substr(0, 4)), m = std::stoi(d.substr(5, 2)), day = std::stoi(d.substr(8));
    int last[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) last[2]++;
    return y >= 1970 && m >= 1 && m <= 12 && day >= 1 && day <= last[m];
}

bool applies(const Json& p, const Local& t) {
    bool weekend = t.weekday == 0 || t.weekday == 6;
    return p.at("enabled") == true && p.at("from") <= t.day && p.at("to") >= t.day &&
           !p.at("periods").empty() &&
           (p.at("repeat") == "每天" || p.at("repeat") == (weekend ? "周六至周日" : "周一至周五"));
}

void periods(const Json& rows) {
    check(rows.is_array() && rows.size() <= 1440, "invalid_period");
    int end = 0;
    for (const auto& p : rows) {
        check(p.is_object() && p.size() == 3 && p.at("start").is_number_integer() &&
                  p.at("end").is_number_integer() && p.at("power").is_number() &&
                  p.at("start") >= end && p.at("end") > p.at("start") && p.at("end") <= 1440 &&
                  std::abs(p.at("power").get<double>()) <= 1e8,
              "invalid_period");
        end = p.at("end").get<int>();
    }
}

void validate_plan(const Json& v) {
    const auto& target = v.count("target") ? v.at("target") : Json(nullptr);

    check((target == "ess" || target == "pcc") &&
              (v.at("interpolation") == "step" || v.at("interpolation") == "linear") &&
              (v.at("repeat") == "每天" || v.at("repeat") == "周一至周五" ||
               v.at("repeat") == "周六至周日"),
          "invalid_schedule");

    periods(v.at("periods"));
    check(!v.at("enabled").get<bool>() || !v.at("periods").empty(), "empty_schedule");
}

Intent plan_intent(Json& s, double minute) {
    auto& c = s["settings"];

    Intent result;
    auto& plan = c.at("plan");
    if (s["ready"]["plan"] == true)
        result.active =
            plan_value(plan.at("periods"), minute, plan.at("interpolation") == "linear");

    result.pcc = !result.active.is_null() && plan.at("target") == "pcc";
    if (result.active.is_null()) result.active = 0.;

    return result;
}
}  // namespace ems::strategy
