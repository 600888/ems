#include <algorithm>
#include <cmath>
#include <ctime>

#include "dispatch.h"

namespace ems::strategy {
void expire(Json& s, Millis now) {
    if (s["control"] == "manual" && s["task"].at("expires") <= now) {
        s["task"] = nullptr;
        s["control"] = applies(s["settings"]["plan"], local(s, now)) ? Json("plan") : Json(nullptr);
        s["status"] = "手动租期结束";
    }

    for (auto k : {"agc", "avc", "vpp", "dispatch"}) {
        auto& r = s["remote"];
        if (r.count(k) && (r[k].at("expires") <= now || !live(s, k, r[k].at("channel"), now) ||
                           (r[k].count("day") && r[k].at("day") != local(s, now).day))) {
            r.erase(k);
            if (std::string(k) == "dispatch") s["records"]["schedule"]["rows"] = Json::array();
        }
    }
}

void refresh(Json& s, Millis now) {
    auto& c = s["settings"];
    auto& ready = s["ready"];
    auto age = now - s.at("tick").get<Millis>();
    bool on = s.at("available") == true && age >= 0 && age <= s.value("freshMs", 3000) &&
              s.at("pending").empty();
    auto t = local(s, now);
    ready["plan"] = on && applies(c["plan"], t);
    ready["manual"] = on;
    ready["grid"] = false;

    for (auto k : {"agc", "avc"})
        if (on && c[k]["enabled"] == true && live(s, k, c[k]["channel"], now) &&
            (std::string(k) != "avc" || s.value("qCapable", false)))
            ready["grid"] = true;

    ready["dispatch"] = on && live(s, "dispatch", c["dispatch"]["channel"], now);
    ready["vpp"] = false;

    for (auto& p : s["platforms"]) {
        p["online"] = live(s, "vpp", p.at("value"), now);
        auto& v = c["vpp"];
        p["ready"] = on && p.at("access") == "control" && p["online"] == true &&
                     p.at("value") == v["platform"] && v["from"] <= t.day && v["to"] >= t.day;
        if (p["ready"] == true) ready["vpp"] = true;
    }

    if (age < 0 || age > s.value("freshMs", 3000)) s["status"] = "策略进程未就绪或数据已过期";
}

void control(Json& s, const Json& b, const std::string& actor, Millis now) {
    refresh(s, now);
    std::string source = b.at("source");
    check(s["ready"].count(source) && s["ready"].at(source) == true, "strategy_not_ready");
    check((source == "manual") == bool(b.count("manual")) &&
              (source == "vpp") == bool(b.count("platform")),
          "invalid_control_payload");
    if (source == "vpp") check(b.at("platform") == s["settings"]["vpp"]["platform"], "invalid_vpp");
    s["task"] = nullptr;

    if (source == "manual") {
        const auto& m = b.at("manual");
        validate("manual", m, s);
        double value = m.at("power").get<double>() * (m.at("direction") == "charge" ? -1 : 1);
        auto& bounds = s.at("bounds").at(m.at("scope").get<std::string>());
        check(value >= bounds.at(0) && value <= bounds.at(1) && b.at("reason") == m.at("reason"),
              "manual_outside_limits");
        s["settings"]["manual"] = m;

        s["task"] = {{"operator", actor},
                     {"started", now},
                     {"expires", now + m.at("minutes").get<Millis>() * 60000},
                     {"soc", s.at("soc")},
                     {"limit", value},
                     {"constraint", "等待策略计算"}};
    }

    s["control"] = source;
    s["failed"] = false;
    s["remote"] = Json::object();
    s["records"]["schedule"]["rows"] = Json::array();
    s["status"] = "已受理，等待策略计算";
}

Intent resolve_intent(Json& s, double minute) {
    const auto& mode = s.at("control");
    if (mode == "plan") return plan_intent(s, minute);
    if (mode == "manual") return manual_intent(s);
    if (mode != nullptr) return remote_intent(s, minute);

    return {};
}
}  // namespace ems::strategy
