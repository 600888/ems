#include <algorithm>
#include <cmath>

#include "power.h"

namespace ems::strategy::power {
void validate_di(const Json& v, const Json& s) {
    check(s.contains("binding") && s.at("binding").contains("emergency"), "di_unbound");
    const auto& wiring = s.at("binding").at("emergency");
    for (auto key : {"device", "port", "contact", "mode"})
        check(v.at(key) == wiring.at(key), "di_wiring_mismatch");

    check(v.at("restart") == "manual", "di_wiring_mismatch");
}

void interlock(Json& s, bool closed, Millis time) {
    const auto& v = s.at("settings").at("di");
    const auto& wiring = s.at("binding").at("emergency");
    const char* contact = closed ? "closed" : "open";
    bool trigger = wiring.at("contact") == contact;

    s["power"]["emergency"] = {{"time", time},
                               {"contact", contact},
                               {"triggered", trigger},
                               {"inverter", ""},
                               {"battery", ""}};

    bool enabled = v.at("enabled") == true;
    if (enabled) validate_di(v, s);

    if (trigger != s.value("diActive", false)) {
        record(s, "di", time, wiring.at("port"), trigger ? "急停信号触发" : "急停信号解除",
               enabled ? "闭锁策略输出" : "仅监视",
               enabled ? (trigger ? "撤销接管" : "等待人工接管") : "已记录");
        s["diActive"] = trigger;
    }

    if (trigger && enabled) {
        s["control"] = nullptr;
        s["task"] = nullptr;
        s["remote"] = Json::object();
        s["available"] = false;
        s["records"]["schedule"]["rows"] = Json::array();
    }
}
}  // namespace ems::strategy::power
