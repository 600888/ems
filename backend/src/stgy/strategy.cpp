#include "strategy.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <stdexcept>

namespace ems::strategy {
void check(bool ok, const char* reason) {
    if (!ok) throw std::invalid_argument(reason);
}

Json initial(const std::string& id) {
    static const auto defaults = Json::parse(R"(
{
    "settings": {
        "plan": {
            "enabled": false,
            "name": "日计划",
            "target": "ess",
            "from": "2020-01-01",
            "to": "2099-12-31",
            "repeat": "每天",
            "interpolation": "step",
            "periods": []
        },
        "manual": {
            "scope": "all",
            "direction": "idle",
            "power": 0,
            "minutes": 15,
            "reason": ""
        },
        "agc": {
            "enabled": false,
            "channel": "",
            "target": "储能净功率",
            "validSeconds": 30,
            "heartbeat": 15,
            "min": 0,
            "max": 0
        },
        "avc": {
            "enabled": false,
            "channel": "",
            "target": "无功功率",
            "validSeconds": 30,
            "heartbeat": 15,
            "min": 0,
            "max": 0
        },
        "demand": {
            "enabled": false,
            "meter": "",
            "limit": 0,
            "window": 15,
            "margin": 0,
            "lead": 3,
            "instant": false,
            "cap": 0,
            "discharge": false
        },
        "export": {
            "enabled": false,
            "mode": "zero",
            "allowed": 0,
            "margin": 0,
            "hysteresis": 0,
            "stable": 30,
            "interval": 1,
            "timeout": 5,
            "charge": false,
            "pv": false
        },
        "vpp": {
            "platform": "",
            "target": "储能有功功率",
            "from": "2020-01-01",
            "to": "2099-12-31",
            "validSeconds": 30,
            "heartbeat": 15
        },
        "dispatch": {
            "channel": "",
            "target": "储能净功率",
            "format": "instant",
            "interpolation": "阶梯",
            "heartbeat": 15
        }
    },
    "control": null,
    "task": null,
    "budget": null,
    "status": "等待策略进程或点位绑定",
    "ready": {
        "plan": false,
        "manual": false,
        "grid": false,
        "vpp": false,
        "dispatch": false
    },
    "channels": {
        "manual": [{"value":"all","label":"全部储能单元"}],
        "agc": [],
        "avc": [],
        "dispatch": [],
        "demand": []
    },
    "platforms": [],
    "trends": {"agc":[],"avc":[],"manual":[],"demand":[],"export":[]},
    "records": {
        "schedule": {"headers":["执行时段","目标类型","目标功率","指令来源","状态"],"rows":[]}
    },
    "remote": {},
    "beats": {},
    "pending": [],
    "routes": [],
    "zone": "Asia/Shanghai",
    "tick": 0,
    "available": false
}
)");
    auto s = defaults;
    s["domain"] = id;
    s["label"] = id;

    for (auto k : {"agc", "avc", "dispatch", "vpp"})
        s["records"][k] = {{"headers", {"接收时间", "指令类型", "请求值", "指令来源", "处理结果"}},
                           {"rows", Json::array()}};

    return s;
}

namespace {
struct Local {
    std::string day, clock;
    int weekday;
};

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

bool has(const Json& options, const Json& key) {
    return std::any_of(options.begin(), options.end(),
                       [&](const auto& o) { return o.at("value") == key; });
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

bool live(const Json& s, const std::string& key, const Json& id, Millis now) {
    const auto& beats = s.at("beats");
    const auto& config = s.at("settings").at(key);
    if (!beats.count(key) || beats.at(key).at("id") != id) return false;

    auto age = now - beats.at(key).at("time").get<Millis>();
    return age >= 0 && age < config.at("heartbeat").get<double>() * 1000;
}
}  // namespace

void validate(const std::string& k, const Json& v, const Json& s) {
    const auto defaults = initial("").at("settings");
    check(defaults.count(k) && v.is_object() && v.size() == defaults.at(k).size(),
          "invalid_strategy_section");

    for (auto it = defaults.at(k).begin(); it != defaults.at(k).end(); ++it) {
        const auto& x = v.at(it.key());
        if (it->is_number())
            check(x.is_number() && std::abs(x.get<double>()) <= 1e8, "invalid_strategy_number");
        else if (it->is_string())
            check(x.is_string() && !x.get<std::string>().empty() &&
                      x.get<std::string>().size() <= 256 &&
                      x.get<std::string>().find_first_not_of(" \t\r\n") != std::string::npos,
                  "invalid_strategy_text");
        else
            check(it->type() == x.type(), "invalid_strategy_type");
    }

    if (v.count("from"))
        check(date_ok(v.at("from")) && date_ok(v.at("to")) && v.at("from") <= v.at("to"),
              "invalid_strategy_dates");

    for (auto name : {"heartbeat", "validSeconds"})
        if (v.count(name)) check(v.at(name) > 0 && v.at(name) <= 3600, "invalid_strategy_timeout");

    if (v.count("channel"))
        check(has(s.at("channels").at(k), v.at("channel")), "strategy_channel_unbound");

    const auto& target = v.count("target") ? v.at("target") : Json(nullptr);
    if (k == "plan") {
        check((target == "ess" || target == "pcc") &&
                  (v.at("interpolation") == "step" || v.at("interpolation") == "linear") &&
                  (v.at("repeat") == "每天" || v.at("repeat") == "周一至周五" ||
                   v.at("repeat") == "周六至周日"),
              "invalid_schedule");

        periods(v.at("periods"));
        check(!v.at("enabled").get<bool>() || !v.at("periods").empty(), "empty_schedule");
    } else if (k == "manual") {
        check(has(s.at("channels").at(k), v.at("scope")) && v.at("minutes").is_number_integer() &&
                  v.at("minutes") > 0 && v.at("minutes") <= 1440,
              "invalid_manual_duration");
        check(v.at("direction") == "idle"
                  ? v.at("power") == 0
                  : ((v.at("direction") == "charge" || v.at("direction") == "discharge") &&
                     v.at("power") > 0),
              "invalid_manual_power");
    } else if (k == "demand") {
        double window = v.at("window"), limit = v.at("limit");
        check(has(s.at("channels").at(k), v.at("meter")) && v.at("window").is_number_integer() &&
                  window >= 1 && window <= 1440 && 1440 % int(window) == 0 && limit > 0 &&
                  v.at("lead") >= 0 && v.at("lead") < window * 60 && v.at("margin") >= 0 &&
                  v.at("margin") < limit * window / 60 &&
                  (!v.at("instant").get<bool>() || v.at("cap") > 0),
              "invalid_demand");
    } else if (k == "export") {
        check((v.at("mode") == "zero" || v.at("mode") == "limited") && v.at("allowed") >= 0 &&
                  v.at("margin") >= 0 && v.at("hysteresis") >= 0 && v.at("stable") >= 0 &&
                  v.at("interval") > 0 && v.at("timeout") >= v.at("interval") &&
                  v.at("timeout") <= 3600,
              "invalid_export");
        check(v.at("pv") == false || s.value("pvCapable", false), "pv_control_unavailable");
    } else if (k == "agc" || k == "avc") {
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

    if (k == "demand" || k == "export") {
        auto& d = k == "demand" ? v : s.at("settings").at("demand");
        auto& e = k == "export" ? v : s.at("settings").at("export");
        double floor = e.at("margin").get<double>() -
                       (e.at("mode") == "zero" ? 0 : e.at("allowed").get<double>());
        if (d.at("enabled") == true && e.at("enabled") == true)
            check(floor <= d.at("limit") && (d.at("instant") == false || floor <= d.at("cap")),
                  "incompatible_protections");
    }
}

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
}  // namespace ems::strategy
