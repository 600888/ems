#include "strategy.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <stdexcept>

#include "dispatch/dispatch.h"
#include "power/power.h"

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
    power::initialize(s);
    s["domain"] = id;
    s["label"] = id;

    for (auto k : {"agc", "avc", "dispatch", "vpp"})
        s["records"][k] = {{"headers", {"接收时间", "指令类型", "请求值", "指令来源", "处理结果"}},
                           {"rows", Json::array()}};

    return s;
}

bool has(const Json& options, const Json& key) {
    return std::any_of(options.begin(), options.end(),
                       [&](const auto& o) { return o.at("value") == key; });
}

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

    if (k == "plan")
        validate_plan(v);
    else if (k == "manual")
        validate_manual(v, s);
    else if (k == "agc" || k == "avc" || k == "vpp" || k == "dispatch")
        validate_remote(k, v, s);
    else
        power::validate_section(k, v, s);
}
}  // namespace ems::strategy
