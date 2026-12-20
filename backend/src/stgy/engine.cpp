#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

#include "strategy.h"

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

namespace {
constexpr double inf = std::numeric_limits<double>::infinity();

void track(Json& s, const std::string& key, Millis time, double actual, Json request = nullptr,
           Json target = nullptr) {
    auto& rows = s["trends"][key];
    if (!rows.empty() && rows.back().at("time") >= time) return;

    rows.push_back({{"time", time}, {"actual", actual}, {"request", request}, {"target", target}});
    if (rows.size() > 120) rows.erase(rows.begin());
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

struct Range {
    double low{}, high{};
};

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
                               double target) {
    double total = 0;
    for (std::size_t i = 0; i < values.size(); i++) {
        values[i] = std::clamp(values[i], ranges[i].low, ranges[i].high);
        total += values[i];
    }

    auto limits = sum(ranges);
    double delta = std::clamp(target, limits.low, limits.high) - total;
    double capacity = delta > 0 ? limits.high - total : total - limits.low;
    if (capacity > 0)
        for (std::size_t i = 0; i < values.size(); i++) {
            double free = delta > 0 ? ranges[i].high - values[i] : values[i] - ranges[i].low;
            values[i] += delta * free / capacity;
        }

    return values;
}
}  // namespace

std::vector<Setpoint> advance(Json& s, const Input& in, Millis now) {
    expire(s, now);
    auto& c = s["settings"];
    auto& e = c["export"];
    const auto& mode = s["control"];
    s["status"] = "监视中";
    s["gap"] = 0.;
    s["exportGap"] = 0.;
    s["tick"] = now;
    check(!in.units.empty() && std::isfinite(in.grid) && in.time <= now &&
              now - in.time <= s.value("freshMs", 3000),
          "invalid_sample");
    auto localTime = (now + (s["zone"] == "Asia/Shanghai" ? 28800000 : 0)) % 86400000;
    double minute = localTime / 60000.;
    std::set<std::string> seen;
    std::vector<double> p, q;
    std::vector<Range> ranges, hard;
    double actual = 0, reactive = 0, soc = 0, energyCapacity = 0;
    s["qCapable"] = true;

    for (auto& u : in.units) {
        check(seen.insert(u.id).second && u.low <= 0 && u.high >= 0 && u.ramp > 0 && u.kva > 0 &&
                  std::abs(u.reactive) <= u.kva,
              "invalid_unit");
        if (u.q_point.empty()) s["qCapable"] = false;
        double capacity = std::sqrt(std::max(0., u.kva * u.kva - u.reactive * u.reactive));
        Range r{std::max(-capacity, u.low), std::min(capacity, u.high)};
        hard.push_back(r);
        ranges.push_back({std::clamp(u.actual - u.ramp, r.low, r.high),
                          std::clamp(u.actual + u.ramp, r.low, r.high)});
        actual += u.actual;
        reactive += u.reactive;
        soc += u.soc * u.capacity;
        energyCapacity += u.capacity;
        p.push_back(u.actual);
        q.push_back(u.reactive);
    }

    s["soc"] = soc / energyCapacity;
    track(s, "export", in.time, in.grid);
    track(s, "demand", in.time, std::max(0., in.grid));
    double cap = demand(s, in, now, localTime);
    double lower = actual + in.grid + in.pv_drop - cap, upper = inf;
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

    auto bounds = sum(hard);
    s["bounds"] = Json::object();

    auto add = [&](std::string id, Range r, double rest) {
        s["bounds"][id] =
            Json::array({std::max(r.low, lower - rest), std::min(r.high, upper - rest)});
    };

    add("all", bounds, 0);
    for (std::size_t i = 0; i < p.size(); i++) add(in.units[i].id, hard[i], actual - p[i]);
    s["available"] = true;
    refresh(s, now);
    Json requested = nullptr, requestedQ = nullptr;
    bool pcc = false;
    std::string scope = "all";
    if (mode == "plan") {
        auto& plan = c.at("plan");
        if (s["ready"]["plan"] == true)
            requested =
                plan_value(plan.at("periods"), minute, plan.at("interpolation") == "linear");

        pcc = !requested.is_null() && plan.at("target") == "pcc";
        if (requested.is_null()) requested = 0.;
    } else if (mode == "manual") {
        auto& m = c.at("manual");
        scope = m.at("scope").get<std::string>();
        requested = m.at("power").get<double>() * (m.at("direction") == "charge" ? -1 : 1);
    } else if (mode != nullptr) {
        auto k = mode == "grid" ? std::string("agc") : mode.get<std::string>();
        auto& remote = s["remote"];
        if (remote.count(k) && s["ready"].at(mode.get<std::string>()) == true) {
            auto& r = remote.at(k);
            if (r.count("periods")) {
                requested = plan_value(r.at("periods"), minute, c[k]["interpolation"] == "线性");

                for (std::size_t i = 0; i < r.at("periods").size(); ++i) {
                    auto& period = r.at("periods")[i];
                    s["records"]["schedule"]["rows"][i][4] = minute < period.at("start") ? "待执行"
                                                             : minute >= period.at("end")
                                                                 ? "已结束"
                                                                 : "执行中";
                }
            } else
                requested = r.at("power");

            pcc = c[k]["target"] == "并网点有功功率";
        }

        if (mode == "grid" && remote.count("avc") && s["qCapable"] == true)
            requestedQ = remote.at("avc").at("power");

        if (requested.is_null() && requestedQ.is_null()) s["status"] = "等待有效调度指令";
    }

    track(s, "agc", in.time, c["agc"]["target"] == "并网点有功功率" ? in.grid : actual,
          mode == "grid" ? requested : Json(nullptr));
    if (s["qCapable"] == true) track(s, "avc", in.time, reactive, requestedQ);
    if (mode == nullptr || !s["pending"].empty()) return {};

    double desired = requested.is_null() ? actual : requested.get<double>();
    if (pcc && !requested.is_null()) desired = actual + in.grid - desired;

    if (scope != "all") {
        check(seen.count(scope) != 0, "manual_scope_unavailable");

        for (std::size_t i = 0; i < p.size(); i++)
            if (in.units[i].id != scope) {
                check(p[i] >= hard[i].low && p[i] <= hard[i].high, "manual_scope_limited");
                desired += p[i];
                ranges[i] = {p[i], p[i]};
            }
    }

    if (c["demand"]["discharge"] != true) lower = std::min(lower, std::max(0., desired));
    const double protection = upper;
    if (e["charge"] != true) upper = std::max(upper, std::min(0., desired));
    Range r = sum(ranges);
    double high = std::min(r.high, upper);
    double target = std::max(r.low, std::min(high, std::max(desired, lower)));
    if (target > upper + 1e-6 || target < lower - 1e-6 || std::abs(target - desired) > 1e-6)
        s["status"] = "受设备或并网保护约束";

    s["gap"] = std::max(0., actual + in.grid + in.pv_drop - cap - target);
    s["exportGap"] = std::max(0., target - protection);
    if (s["exportGap"] > 0) s["status"] = "储能调节不足，仍有上网风险";
    auto allocated = distribute(ranges, p, target);
    if (mode == "manual") {
        s["task"]["limit"] = target;
        s["task"]["constraint"] = s["status"];
        track(s, "manual", in.time, desired, target);
    }

    std::vector<Range> qRanges;
    for (std::size_t i = 0; i < p.size(); i++) {
        auto& u = in.units[i];
        double limit = std::sqrt(
            std::max(0., u.kva * u.kva - std::max(p[i] * p[i], allocated[i] * allocated[i])));
        qRanges.push_back({std::max(-limit, u.q_low), std::min(limit, u.q_high)});
    }

    auto vars = distribute(qRanges, q, requestedQ.is_null() ? reactive : requestedQ.get<double>());
    std::vector<Setpoint> outputs;
    // 限发只使用已核验的限值回读，候选限值不能放宽本轮储能保护。
    auto& pv = in.solar;
    if (e["enabled"] == true && e["pv"] == true && !pv.point.empty()) {
        double next = pv.limit;
        if (target > protection) {
            if (!s.count("originalLimit")) s["originalLimit"] = pv.limit;
            next =
                std::max(pv.limit - pv.step, std::min(pv.limit, pv.upper - (target - protection)));
        } else if (s.count("originalLimit") && !s.count("hold")) {
            double room = std::max(0., protection - target - e.at("hysteresis").get<double>());
            next =
                std::min(pv.limit + std::min(room, pv.step), s.at("originalLimit").get<double>());
            if (pv.limit >= s.at("originalLimit")) s.erase("originalLimit");
        }

        next = std::clamp(next, pv.minimum, pv.maximum);

        if (std::abs(next - pv.limit) > s.value("deadband", 0.01))
            outputs.push_back({pv.point, next});
    }

    for (std::size_t i = 0; i < p.size(); i++) {
        auto& u = in.units[i];
        if (scope != "all" && scope != u.id) continue;

        if ((!requested.is_null() || std::abs(target - actual) > 1e-6) &&
            std::abs(allocated[i] - p[i]) > s.value("deadband", 0.01))
            outputs.push_back({u.p_point, allocated[i]});

        if (!requestedQ.is_null() && std::abs(vars[i] - q[i]) > s.value("deadband", 0.01))
            outputs.push_back({u.q_point, vars[i]});
    }

    if (s["status"] == "监视中") s["status"] = outputs.empty() ? "目标在死区内" : "等待设备反馈";
    return outputs;
}
}  // namespace ems::strategy
