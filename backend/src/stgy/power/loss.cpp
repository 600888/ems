#include <algorithm>
#include <cmath>

#include "power.h"

namespace ems::strategy::power {
namespace {
bool bound(const Json& s, const std::string& k) {
    if (k == "dispatchLoss") return !s.at("channels").at("dispatch").empty();
    return s.contains("binding") &&
           s.at("binding").contains(k == "lcLoss" ? "lc_online" : "logger_online");
}
}  // namespace

void validate_loss(const std::string& k, const Json& v, const Json& s) {
    check(v.at("timeout").is_number_integer() && v.at("timeout") > 0 &&
              v.at("count").is_number_integer() && v.at("count") > 0 && v.at("count") <= 1000 &&
              v.at("window").is_number_integer() && v.at("window") > 0 && v.at("window") <= 86400 &&
              v.at("timeout") <= v.at("window").get<Millis>() * 1000 && v.at("ramp") >= 0 &&
              v.at("ramp") <= 600,
          "invalid_loss_settings");

    check(v.at("action") == "zero" || (k != "lcLoss" && v.at("action") == "hold"),
          "unsupported_loss_action");
    if (v.at("enabled") == true) check(bound(s, k), "loss_source_unbound");
}

void supervise(Json& s, Millis now, double actual, Json& requested) {
    auto& peers = s["power"]["peers"];
    peers = Json::object();
    bool hold = false;
    double scale = 1.;
    for (const std::string k : {"dispatchLoss", "lcLoss", "loggerLoss"}) {
        const auto& c = s.at("settings").at(k);
        bool dispatch = k == "dispatchLoss", lc = k == "lcLoss";
        bool enabled = c.at("enabled") == true;
        if (enabled) validate_loss(k, c, s);
        if (!bound(s, k)) continue;

        auto& state = s["lossState"][k];
        if (state.is_null()) state = {{"hits", Json::array()}, {"start", now}};
        auto window = c.at("window").get<Millis>() * 1000;
        Millis timeout = lc ? 0 : c.at("timeout").get<Millis>();
        Millis since = now;
        bool offline = false;
        if (dispatch) {
            const auto& beats = s.at("beats");
            if (!beats.contains("dispatch") ||
                beats.at("dispatch").at("id") != s.at("settings").at("dispatch").at("channel"))
                continue;

            since = beats.at("dispatch").at("time");
            offline = now - since >= timeout;
        } else {
            auto& signals = s.at("online");
            check(signals.contains(k), "loss_source_unbound");
            if (signals.at(k) == true || !state.value("disconnected", false)) state["start"] = now;
            state["disconnected"] = signals.at(k) == false;
            since = state.at("start");
            offline = signals.at(k) == false && now - since >= timeout;
        }

        auto& hits = state["hits"];
        while (!hits.empty() && hits.front() <= now - window) hits.erase(hits.begin());

        if (offline && !state.value("offline", false)) {
            hits.push_back(now);
            if (hits.size() > 1000) hits.erase(hits.begin());
        }

        state["offline"] = offline;
        peers[k] = {{"online", !offline},
                    {"delay", dispatch ? Json(now - since) : Json(nullptr)},
                    {"count", hits.size()}};
        bool active = offline && enabled &&
                      (lc || now - since >= window || hits.size() >= c.at("count").get<size_t>() ||
                       state.contains("trigger"));
        auto name = dispatch ? "第三方调度" : lc ? "本地控制器 LC" : "数据采集器";
        bool applies = !dispatch || s["control"] == "dispatch";
        if (active != state.contains("trigger")) {
            if (active)
                state["trigger"] = now;
            else
                state.erase("trigger");

            record(s, "fault", now, name, active ? "通信异常" : "通信恢复",
                   active ? (c.at("action") == "zero" ? "有功降零" : "保持当前值") : "解除处置",
                   active ? (applies && s["control"] != nullptr ? "目标受保护约束" : "仅监视")
                          : "已记录");
        }

        if (!active || !applies) continue;

        if (dispatch) {
            s["remote"].erase("dispatch");
            s["records"]["schedule"]["rows"] = Json::array();
        }

        hold = true;

        if (c.at("action") == "zero") {
            double duration = c.at("ramp").get<double>() * 1000;
            double elapsed = static_cast<double>(now - state.at("trigger").get<Millis>());
            double step = s.value("cycleMs", 1000);
            scale =
                std::min(scale, duration <= elapsed + step ? 0. : 1 - step / (duration - elapsed));
        }
    }

    if (hold && s["control"] != nullptr) {
        requested = actual * scale;
        s["status"] = "正在执行通信异常策略";
    }
}
}  // namespace ems::strategy::power
