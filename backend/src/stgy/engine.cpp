#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

#include "dispatch/dispatch.h"
#include "power/allocation.h"
#include "strategy.h"

namespace ems::strategy {
namespace {
using power::distribute;
using power::Range;
using power::sum;

void track(Json& s, const std::string& key, Millis time, double actual, Json request = nullptr,
           Json target = nullptr) {
    auto& rows = s["trends"][key];
    if (!rows.empty() && rows.back().at("time") >= time) return;

    rows.push_back({{"time", time}, {"actual", actual}, {"request", request}, {"target", target}});
    if (rows.size() > 120) rows.erase(rows.begin());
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

    s["socWarning"] = false;
    s["lowRecharge"] = false;
    if (c["socGrid"]["sync"] == true) power::validate_soc("socGrid", c["socGrid"], s);

    for (auto& u : in.units) {
        check(seen.insert(u.id).second && u.soc >= 0 && u.soc <= 100 && u.capacity > 0 &&
                  u.low <= 0 && u.high >= 0 && u.ramp > 0 && u.kva > 0 &&
                  std::abs(u.reactive) <= u.kva,
              "invalid_unit");
        if (u.q_point.empty()) s["qCapable"] = false;
        double capacity = std::sqrt(std::max(0., u.kva * u.kva - u.reactive * u.reactive));
        Range r{std::max(-capacity, u.low), std::min(capacity, u.high)};
        power::protect_soc(s, u, r);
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
    const auto grid = power::grid_bounds(s, in, actual);
    const double transformer = power::overload(s, in, actual);
    const double demand = actual + in.grid + in.pv_drop - power::demand(s, in, now, localTime);
    const double prevention = power::export_limit(s, in, actual, now);
    double lower = std::max({demand, grid.low, transformer});
    double upper = std::min(prevention, grid.high);
    const double required = lower, protection = upper;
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
    auto [requested, requestedQ, pcc, scope] = resolve_intent(s, minute);
    track(s, "agc", in.time, c["agc"]["target"] == "并网点有功功率" ? in.grid : actual,
          mode == "grid" ? requested : Json(nullptr));
    if (s["qCapable"] == true) track(s, "avc", in.time, reactive, requestedQ);
    double desired = requested.is_null() ? actual : requested.get<double>();
    if (pcc && !requested.is_null()) desired = actual + in.grid - desired;
    if (scope == "all" && mode != nullptr) desired = power::recharge(s, desired);
    power::observe(s, in, actual);

    if (scope != "all") {
        check(seen.count(scope) != 0, "manual_scope_unavailable");

        for (std::size_t i = 0; i < p.size(); i++)
            if (in.units[i].id != scope) {
                check(p[i] >= hard[i].low && p[i] <= hard[i].high, "manual_scope_limited");
                desired += p[i];
                ranges[i] = {p[i], p[i]};
            }
    }

    Json fallback = nullptr;
    power::supervise(s, now, actual, fallback);
    if (!fallback.is_null()) desired = fallback.get<double>();
    if (s["socWarning"] == true && s["status"] == "监视中") s["status"] = "SOC 一级预警";
    if (mode == nullptr || !s["pending"].empty()) return {};

    auto import_bound = [&](double value, bool discharge) {
        return discharge ? value : std::min(value, std::max(0., desired));
    };

    lower = std::max({grid.low, import_bound(demand, c["demand"]["discharge"] == true),
                      import_bound(transformer, c["overload"]["dynamic"] == true)});

    if (e["charge"] != true)
        upper = std::min(grid.high, std::max(prevention, std::min(0., desired)));

    Range r = sum(ranges);
    double high = std::min(r.high, upper);
    double target = std::max(r.low, std::min(high, std::max(desired, lower)));
    if (target > upper + 1e-6 || target < lower - 1e-6 || std::abs(target - desired) > 1e-6)
        s["status"] = "受设备或并网保护约束";

    s["gap"] = std::max(0., required - target);
    s["exportGap"] = std::max(0., target - protection);
    if (s["exportGap"] > 0) s["status"] = "储能调节不足，仍有上网风险";
    auto allocated = distribute(ranges, p, target, c["socGrid"]["balance"] == true ? &in : nullptr);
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
    power::curtail(s, in.solar, target - protection, outputs);

    for (std::size_t i = 0; i < p.size(); i++) {
        auto& u = in.units[i];
        if (scope != "all" && scope != u.id) continue;

        if (std::abs(allocated[i] - p[i]) > s.value("deadband", 0.01))
            outputs.push_back({u.p_point, allocated[i]});

        if (!requestedQ.is_null() && std::abs(vars[i] - q[i]) > s.value("deadband", 0.01))
            outputs.push_back({u.q_point, vars[i]});
    }

    if (s["status"] == "监视中") s["status"] = outputs.empty() ? "目标在死区内" : "等待设备反馈";
    return outputs;
}
}  // namespace ems::strategy
