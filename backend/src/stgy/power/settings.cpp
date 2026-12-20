#include <algorithm>
#include <cmath>

#include "power.h"

namespace ems::strategy::power {
void initialize(Json& s) {
    static const auto defaults = Json::parse(R"(
{
    "limits": {
        "meter": "",
        "purchase": "unlimited",
        "purchaseMax": 0,
        "feed": "unlimited",
        "feedMax": 0,
        "feedUnit": "kW",
        "phase": "total",
        "external": false,
        "externalKw": 0
    },
    "overload": {
        "meter": "",
        "enabled": false,
        "parallel": false,
        "capacity": 0,
        "factor": 1,
        "dynamic": false,
        "others": []
    },
    "backup": {
        "enabled": false,
        "reserve": 20,
        "trigger": 15,
        "power": 1,
        "priority": 0
    },
    "socGrid": {
        "balance": false,
        "sync": false,
        "min": 0,
        "max": 100,
        "lowWarn": 15,
        "lowReset": 20,
        "lowStop": 10,
        "lowResume": 15,
        "highWarn": 90,
        "highReset": 85,
        "highStop": 95,
        "highResume": 90,
        "recharge": 5
    },
    "di": {
        "enabled": false,
        "device": "",
        "port": "",
        "contact": "closed",
        "mode": "stop",
        "restart": "manual"
    },
    "dispatchLoss": {
        "enabled": false,
        "timeout": 5000,
        "window": 30,
        "count": 3,
        "action": "zero",
        "ramp": 0
    }
}
)");
    auto& c = s["settings"];
    c.update(defaults);
    c["socIsland"] = c["socGrid"];
    for (auto key : {"loggerLoss", "lcLoss"}) c[key] = c["dispatchLoss"];
    static const auto empty = Json::parse(R"(
{
    "gridConnected": null,
    "meters": [],
    "devices": [],
    "ratedKw": null,
    "grid": [],
    "loads": {},
    "soc": [],
    "units": [],
    "rechargePower": null,
    "emergency": null,
    "peers": {},
    "events": {
        "di": [],
        "fault": []
    }
}
)");
    s["power"] = empty;
}

void validate_section(const std::string& k, const Json& v, const Json& s) {
    if (k == "demand")
        validate_demand(v, s);
    else if (k == "export")
        validate_export(v, s);
    else if (k == "limits")
        validate_limits(v, s);
    else if (k == "overload")
        validate_overload(v, s);
    else if (k == "backup")
        validate_backup(v, s);
    else if (k == "socGrid" || k == "socIsland")
        validate_soc(k, v, s);
    else if (k == "di")
        validate_di(v, s);
    else if (k == "dispatchLoss" || k == "lcLoss" || k == "loggerLoss")
        validate_loss(k, v, s);
    else
        check(false, "invalid_strategy_section");

    if (k == "demand" || k == "export" || k == "limits" || k == "overload") {
        auto& d = k == "demand" ? v : s.at("settings").at("demand");
        auto& e = k == "export" ? v : s.at("settings").at("export");
        auto& limits = k == "limits" ? v : s.at("settings").at("limits");
        auto& overload = k == "overload" ? v : s.at("settings").at("overload");
        if (e.at("enabled") != true) return;

        double floor = e.at("margin").get<double>() -
                       (e.at("mode") == "zero" ? 0 : e.at("allowed").get<double>());
        if (limits.at("purchase") == "limited")
            check(floor <= limits.at("purchaseMax"), "incompatible_protections");

        if (overload.at("enabled") == true && overload.at("parallel") == false)
            check(floor <=
                      overload.at("capacity").get<double>() * overload.at("factor").get<double>(),
                  "incompatible_protections");

        if (d.at("enabled") == true)
            check(floor <= d.at("limit") && (d.at("instant") == false || floor <= d.at("cap")),
                  "incompatible_protections");
    }
}

}  // namespace ems::strategy::power
