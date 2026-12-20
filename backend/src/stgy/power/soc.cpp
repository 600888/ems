#include <algorithm>
#include <cmath>

#include "power.h"

namespace ems::strategy::power {
void validate_soc(const std::string& k, const Json& v, const Json& s) {
    for (auto& x : v)
        if (x.is_number()) check(x >= 0 && x <= 100, "invalid_soc_settings");

    check(v.at("max").get<double>() - v.at("min").get<double>() >= 7, "invalid_soc_settings");
    const auto& backup = s.at("settings").at("backup");
    if (k == "socGrid" && backup.at("enabled") == true)
        check(backup.at("reserve") <= v.at("max"), "invalid_backup");

    if (v.at("sync") != true) return;

    check(v.at("min") >= v.at("lowStop") && v.at("max") <= v.at("highStop") &&
              v.at("lowStop") <= v.at("lowWarn") && v.at("lowStop") < v.at("lowResume") &&
              v.at("lowResume") <= v.at("lowReset") && v.at("lowWarn") < v.at("lowReset") &&
              v.at("lowReset") < v.at("highReset") && v.at("highReset") < v.at("highWarn") &&
              v.at("highReset") <= v.at("highResume") && v.at("highResume") < v.at("highStop") &&
              v.at("highWarn") <= v.at("highStop"),
          "invalid_soc_settings");

    if (k == "socGrid") {
        check(v.at("recharge") < v.at("lowStop"), "invalid_soc_settings");
        check(s.contains("binding") && s.at("binding").contains("soc_recharge_kw"),
              "soc_recharge_unbound");
    }
}

void protect_soc(Json& s, const Unit& u, Range& r) {
    const auto& c = s.at("settings");
    const auto& v = c.at("socGrid");
    const auto& b = c.at("backup");
    if (u.soc <= v.at("min") || (b.at("enabled") == true && u.soc <= b.at("reserve"))) r.high = 0;
    if (u.soc >= v.at("max")) r.low = 0;
    if (v.at("sync") != true) return;

    auto& latch = s["protectionLocks"][u.id];

    auto locked = [&](const char* key, bool trip, bool recover) {
        bool active = trip || (latch[key] == true && !recover);
        latch[key] = active;
        return active;
    };

    if (locked("low", u.soc <= v.at("lowStop"), u.soc >= v.at("lowResume"))) r.high = 0;
    if (locked("high", u.soc >= v.at("highStop"), u.soc <= v.at("highResume"))) r.low = 0;
    bool low = locked("warnLow", u.soc <= v.at("lowWarn"), u.soc >= v.at("lowReset"));
    bool high = locked("warnHigh", u.soc >= v.at("highWarn"), u.soc <= v.at("highReset"));
    if (low || high) s["socWarning"] = true;

    if (locked("recharge", u.soc <= v.at("recharge"), u.soc >= v.at("lowResume")))
        s["lowRecharge"] = true;
}
}  // namespace ems::strategy::power
