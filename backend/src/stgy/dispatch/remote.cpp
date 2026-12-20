#include <algorithm>
#include <cmath>
#include <ctime>

#include "dispatch.h"

namespace ems::strategy {
bool live(const Json& s, const std::string& key, const Json& id, Millis now) {
    const auto& beats = s.at("beats");
    const auto& config = s.at("settings").at(key);
    if (!beats.count(key) || beats.at(key).at("id") != id) return false;

    auto age = now - beats.at(key).at("time").get<Millis>();
    return age >= 0 && age < config.at("heartbeat").get<double>() * 1000;
}

void validate_remote(const std::string& k, const Json& v, const Json& s) {
    for (auto name : {"heartbeat", "validSeconds"})
        if (v.count(name)) check(v.at(name) > 0 && v.at(name) <= 3600, "invalid_strategy_timeout");

    if (v.count("channel"))
        check(has(s.at("channels").at(k), v.at("channel")), "strategy_channel_unbound");

    const auto& target = v.count("target") ? v.at("target") : Json(nullptr);
    if (k == "agc" || k == "avc") {
        check(v.at("min") < v.at("max") &&
                  (k == "agc" ? (target == "储能净功率" || target == "并网点有功功率")
                              : target == "无功功率"),
              "invalid_grid_limits");
    } else if (k == "vpp") {
        check(has(s.at("platforms"), v.at("platform")) &&
                  (target == "储能有功功率" || target == "并网点有功功率"),
              "invalid_vpp");
    } else if (k == "dispatch") {
        check((target == "并网点有功功率" || target == "储能净功率") &&
                  (v.at("format") == "instant" || v.at("format") == "schedule") &&
                  (v.at("interpolation") == "阶梯" || v.at("interpolation") == "线性"),
              "invalid_dispatch");
    }
}

void receive(Json& s, const Json& b, const std::string& actor, Millis now) {
    std::string k = b.at("section"), id = b.at("channel");
    const auto& routes = s.at("routes");

    check(std::any_of(routes.begin(), routes.end(),
                      [&](const auto& r) {
                          return r.at("actor") == actor && r.at("id") == id && r.at("section") == k;
                      }),
          "strategy_channel_denied");

    auto& c = s["settings"].at(k);
    check(c.at(k == "vpp" ? "platform" : "channel") == id, "strategy_channel_unbound");
    auto sent = b.at("sent_at").get<Millis>();
    check(b.at("sent_at").is_number_integer() && sent <= now && sent >= now - 5000 &&
              (!s["beats"].count(k) || sent > s["beats"][k].at("time")),
          "strategy_stale_intent");
    s["beats"][k] = {{"time", sent}, {"id", id}};
    auto t = local(s, now);
    if (k == "vpp") {
        s["heartbeatLabel"] = t.clock;

        for (auto& p : s["platforms"])
            if (p["value"] == id) p["lastHeartbeat"] = t.clock;
    }

    refresh(s, now);
    if (!b.count("power") && !b.count("periods")) return;

    bool grid = k == "agc" || k == "avc";
    auto source = grid ? std::string("grid") : k;
    check(s["control"] == source && s["ready"][source] == true && (!grid || c["enabled"] == true) &&
              (k != "avc" || s.value("qCapable", false)) && sent >= s.value("since", Millis(0)),
          "strategy_source_inactive");
    bool schedule = k == "dispatch" && c["format"] == "schedule";
    check(bool(b.count("periods")) == schedule && bool(b.count("power")) != schedule,
          "invalid_intent_format");
    auto unit = k == "avc" ? " kvar" : " kW";
    Json r = {{"channel", id},
              {"expires",
               sent + Millis(1000 * c.value("validSeconds", c.at("heartbeat").get<double>()))}};
    check(r["expires"] > now, "strategy_stale_intent");
    std::string value;
    if (schedule) {
        periods(b.at("periods"));
        check(!b.at("periods").empty(), "empty_schedule");
        r["periods"] = b.at("periods");
        r["day"] = t.day;
        r["expires"] = now + 86400000;
        value = std::to_string(r["periods"].size()) + " 段";
        auto& rows = s["records"]["schedule"]["rows"];
        rows = Json::array();

        for (const auto& p : r["periods"]) {
            auto clock = [](int n) {
                return std::to_string(n / 60) + ":" + (n % 60 < 10 ? "0" : "") +
                       std::to_string(n % 60);
            };

            rows.push_back(
                Json::array({clock(p.at("start")) + " – " + clock(p.at("end")), c.at("target"),
                             p.at("power").dump() + unit, id, "已接收"}));
        }
    } else {
        const auto& p = b.at("power");
        check(p.is_number() && std::abs(p.get<double>()) <= 1e8 &&
                  (!grid || (p >= c["min"] && p <= c["max"])),
              "intent_outside_limits");
        r["power"] = p;
        value = p.dump() + unit;
    }

    s["remote"][k] = r;
    auto& rows = s["records"][k]["rows"];
    rows.insert(rows.begin(), Json::array({t.clock, k, value, id, "已接收"}));
    if (rows.size() > 40) rows.erase(rows.end() - 1);
}

Intent remote_intent(Json& s, double minute) {
    auto& c = s["settings"];
    const auto& mode = s["control"];
    Intent result;
    auto k = mode == "grid" ? std::string("agc") : mode.get<std::string>();
    auto& remote = s["remote"];
    if (remote.count(k) && s["ready"].at(mode.get<std::string>()) == true) {
        auto& r = remote.at(k);
        if (r.count("periods")) {
            result.active = plan_value(r.at("periods"), minute, c[k]["interpolation"] == "线性");

            for (std::size_t i = 0; i < r.at("periods").size(); ++i) {
                auto& period = r.at("periods")[i];
                s["records"]["schedule"]["rows"][i][4] = minute < period.at("start")  ? "待执行"
                                                         : minute >= period.at("end") ? "已结束"
                                                                                      : "执行中";
            }
        } else
            result.active = r.at("power");

        result.pcc = c[k]["target"] == "并网点有功功率";
    }

    if (mode == "grid" && remote.count("avc") && s["qCapable"] == true)
        result.reactive = remote.at("avc").at("power");

    if (result.active.is_null() && result.reactive.is_null()) s["status"] = "等待有效调度指令";

    return result;
}
}  // namespace ems::strategy
