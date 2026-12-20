#include <algorithm>
#include <cmath>

#include "power.h"

namespace ems::strategy::power {
namespace {
void append(Json& rows, Millis time, double actual, Millis interval) {
    if (!rows.empty()) {
        auto last = rows.back().at("time").get<Millis>();
        if (time < last) return;
        if (time / interval == last / interval) rows.erase(rows.end() - 1);
    }

    rows.push_back({{"time", time}, {"actual", actual}});
    if (rows.size() > 241) rows.erase(rows.begin());
}
}  // namespace

void observe(Json& s, const Input& in, double actual) {
    auto& p = s["power"];
    s["sampleTime"] = in.time;
    s["connectionTime"] = in.time;
    p["gridConnected"] = true;
    append(p["grid"], in.time, in.grid, 60000);
    append(p["soc"], in.time, s.at("soc"), 180000);
    p["units"] = Json::array();

    for (const auto& u : in.units) {
        std::string label = u.id;
        for (auto& option : s.at("channels").at("manual"))
            if (option.at("value") == u.id) label = option.at("label").get<std::string>();

        p["units"].push_back({{"label", label}, {"soc", u.soc}});
    }

    const bool backup =
        s.at("settings").at("backup").at("enabled") == true && s.value("charging", false) &&
        s.at("control") != nullptr &&
        (s.at("control") != "manual" || s.at("settings").at("manual").at("scope") == "all");
    p["rechargePower"] = backup ? std::max(0., -actual) : 0.;
    for (auto& [id, load] : in.loads) append(p["loads"][id], in.time, load, 60000);
}

void record(Json& s, const std::string& key, Millis time, const std::string& object,
            const std::string& event, const std::string& action, const std::string& result) {
    auto& rows = s["power"]["events"][key];

    rows.insert(rows.begin(), Json{{"time", time},
                                   {"object", object},
                                   {"event", event},
                                   {"action", action},
                                   {"result", result}});

    if (rows.size() > 100) rows.erase(rows.end() - 1);
}

Json view(const Json& s, Millis now) {
    auto p = s.at("power");
    const Json empty = Json::object();
    const auto& binding = s.contains("binding") ? s.at("binding") : empty;

    p["capabilities"] = {{"gridMeter", binding.value("grid", "")},
                         {"socRecharge", binding.contains("soc_recharge_kw")},
                         {"dispatchLoss", !s.at("channels").at("dispatch").empty()},
                         {"lcLoss", binding.contains("lc_online")},
                         {"loggerLoss", binding.contains("logger_online")}};

    auto fresh = [&](Millis stamp) {
        return stamp > 0 && stamp <= now && now - stamp <= s.value("freshMs", 3000);
    };

    if (!fresh(s.value("connectionTime", Millis(0)))) p["gridConnected"] = nullptr;
    if (!p["emergency"].is_null() && !fresh(p["emergency"].at("time"))) p["emergency"] = nullptr;

    if (!fresh(s.value("sampleTime", Millis(0)))) {
        p["units"] = Json::array();
        p["peers"] = Json::object();
        p["rechargePower"] = nullptr;

        auto stale = [&](Json& rows) {
            if (!rows.empty()) rows.push_back({{"time", now}, {"actual", nullptr}});
        };

        stale(p["grid"]);
        stale(p["soc"]);
        for (auto& rows : p["loads"]) stale(rows);
    }

    if (!p["meters"].empty())
        p["loads"][p["meters"].front().at("value").get<std::string>()] = p["grid"];

    return p;
}
}  // namespace ems::strategy::power
