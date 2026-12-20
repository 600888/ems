#include "bindings.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "power/power.h"

namespace ems::strategy {
void validate_site(const Json& cfg) {
    check(cfg.at("enable_output").is_boolean() && cfg.at("cycle_ms").is_number_integer(),
          "invalid_strategy_settings");
    int cycle = cfg.at("cycle_ms");
    check(cycle >= 200 && cycle <= 3000 && cfg.at("domains").is_array() &&
              cfg.at("domains").size() <= 32,
          "invalid_strategy_cycle");
    std::set<std::string> domains, devices, points;

    auto unique = [](std::set<std::string>& keys, const std::string& id) {
        check(!id.empty() && id.size() <= 64 && keys.insert(id).second,
              "duplicate_strategy_binding");
    };

    if (cfg.at("enable_output") == true)
        check(!cfg.at("station_id").get<std::string>().empty() && !cfg.at("domains").empty(),
              "missing_station");

    for (const auto& d : cfg.at("domains")) {
        auto required = [](const Json& row, std::initializer_list<const char*> keys) {
            for (auto key : keys)
                check(!row.at(key).get<std::string>().empty() &&
                          row.at(key).get<std::string>().size() <= 128,
                      "missing_binding");
        };

        required(d, {"label", "connected"});

        for (auto key : {"rated_kw", "soc_recharge_kw"})
            if (d.contains(key))
                check(d.at(key).is_number() && d.at(key) > 0 && d.at(key) <= 1e8,
                      "invalid_power_binding");

        if (d.contains("transformers")) {
            auto& meters = d.at("transformers");
            check(meters.is_array() && meters.size() >= 2 && meters.size() <= 16,
                  "invalid_parallel_binding");
            double total = 0;
            for (auto& meter : meters) {
                unique(points, meter.at("meter"));
                required(meter, {"label"});
                double share = meter.at("share");
                check(share > 0 && share < 1, "invalid_parallel_binding");
                total += share;
            }

            check(std::abs(total - 1) < 1e-6, "invalid_parallel_binding");
        }

        if (d.contains("emergency")) {
            const auto& di = d.at("emergency");
            required(di, {"device", "label", "port", "point"});
            unique(points, di.at("point"));
            check((di.at("mode") == "trip" || di.at("mode") == "stop") &&
                      (di.at("contact") == "open" || di.at("contact") == "closed"),
                  "invalid_di_binding");

            for (auto key : {"inverter_stopped", "battery_tripped"})
                if (di.contains(key)) unique(points, di.at(key));
        }

        for (auto key : {"lc_online", "logger_online"})
            if (d.contains(key)) unique(points, d.at(key));

        check(d.at("routes").is_array() && d.at("max_age_ms").is_number_integer() &&
                  d.at("skew_ms").is_number_integer(),
              "invalid_domain");

        if (d.count("pv")) {
            auto& pv = d.at("pv");
            required(pv, {"actual", "upper", "lower"});
            unique(points, pv.at("actual"));

            if (pv.count("limit_set")) {
                unique(devices, pv.at("id"));
                unique(points, pv.at("limit_set"));
                required(pv, {"limit_readback", "remote"});
                check(pv.at("ramp_kw_s").get<double>() > 0 &&
                          pv.at("maximum").get<double>() > pv.at("minimum").get<double>() &&
                          pv.at("minimum") >= 0,
                      "invalid_pv_limits");
            }
        }

        unique(domains, d.at("id"));
        unique(points, d.at("grid"));
        unique(points, d.at("energy"));

        check(d.at("units").is_array() && !d.at("units").empty() && d.at("units").size() <= 64 &&
                  d.at("max_age_ms") >= cycle && d.at("max_age_ms") <= 30000 &&
                  d.at("skew_ms") >= 0 && d.at("skew_ms") <= d.at("max_age_ms") &&
                  d.at("import_max").get<double>() > 0 && d.at("deadband").get<double>() >= 0,
              "invalid_domain_limits");

        if (cfg.at("enable_output") == true)
            check(d.at("commissioned") == true, "commissioning_required");

        std::set<std::string> routes;
        for (const auto& r : d.at("routes")) {
            required(r, {"id", "label", "actor"});
            if (r.at("section") == "vpp") required(r, {"protocol"});
            std::string k = r.at("section");
            check((k == "agc" || k == "avc" || k == "vpp" || k == "dispatch") &&
                      !r.at("actor").get<std::string>().empty(),
                  "invalid_remote_route");
            unique(routes, k + ":" + r.at("id").get<std::string>());
        }

        for (const auto& u : d.at("units")) {
            required(
                u, {"label", "remote", "fault", "bms_fault", "soc", "charge_max", "discharge_max",
                    "bms_charge_max", "bms_discharge_max", "charge_allowed", "discharge_allowed"});
            check(u.at("capacity_kwh").get<double>() > 0, "invalid_capacity");
            if (u.count("q_set")) required(u, {"q_min", "q_max"});
            unique(devices, u.at("id"));
            check(u.at("id") != "all", "invalid_unit_id");
            for (auto name : {"p", "q", "p_set"}) unique(points, u.at(name));
            if (u.count("q_set")) unique(points, u.at("q_set"));
            double min = u.at("soc_min"), max = u.at("soc_max"), h = u.at("soc_hysteresis");
            check(min >= 0 && max <= 100 && h >= 0 && max - min > 2 * h &&
                      u.at("kva").get<double>() > 0 && u.at("ramp_kw_s").get<double>() > 0,
                  "invalid_unit_limits");
        }
    }
}

void bind_domain(Json& s, const Json& d) {
    s["binding"] = d;
    auto& p = s["power"];
    p["ratedKw"] = d.contains("rated_kw") ? d.at("rated_kw") : Json(nullptr);
    p["meters"] = Json::array();
    p["devices"] = Json::array();
    s["shares"] = Json::object();

    if (d.contains("grid")) {
        p["meters"].push_back({{"value", d.at("grid")},
                               {"label", d.at("label").get<std::string>() + " · 并网点有功"}});

        for (auto key : {"limits", "overload"}) {
            auto& meter = s["settings"][key]["meter"];
            if (meter == "") meter = d.at("grid");
        }
    }

    if (d.contains("transformers"))
        for (auto& t : d.at("transformers")) {
            p["meters"].push_back({{"value", t.at("meter")}, {"label", t.at("label")}});
            s["shares"][t.at("meter").get<std::string>()] = t.at("share");
        }

    if (d.contains("emergency")) {
        const auto& di = d.at("emergency");
        p["devices"].push_back({{"value", di.at("device")},
                                {"label", di.at("label")},
                                {"ports", Json::array({di.at("port")})}});
        auto& v = s["settings"]["di"];
        if (v["enabled"] == false)
            for (auto key : {"device", "port", "contact", "mode"}) v[key] = di.at(key);
    }

    s["label"] = d.at("label");
    s["deadband"] = d.at("deadband");
    s["routes"] = d.at("routes");
    auto& channels = s["channels"];
    for (auto k : {"agc", "avc", "dispatch"}) channels[k] = Json::array();
    channels["demand"] =
        Json::array({{{"value", d.at("energy")},
                      {"label", d.at("label").get<std::string>() + " · 正向有功电量"}}});
    channels["manual"] = Json::array({{{"value", "all"}, {"label", "全部储能单元"}}});
    s["outputs"] = Json::array();
    s["pvCapable"] = d.count("pv") && d.at("pv").count("limit_set");
    if (s["pvCapable"] == true) s["outputs"].push_back(d.at("pv").at("limit_set"));

    for (const auto& u : d.at("units")) {
        channels["manual"].push_back({{"value", u.at("id")}, {"label", u.at("label")}});
        s["outputs"].push_back(u.at("p_set"));
        if (u.count("q_set")) s["outputs"].push_back(u.at("q_set"));
    }

    s["platforms"] = Json::array();

    for (const auto& r : d.at("routes")) {
        std::string k = r.at("section");
        Json option = {{"value", r.at("id")}, {"label", r.at("label")}};
        if (k == "vpp") {
            option.update(Json{{"access", "control"},
                               {"protocol", r.at("protocol")},
                               {"lastHeartbeat", s.value("heartbeatLabel", std::string("—"))},
                               {"online", false},
                               {"ready", false}});
            s["platforms"].push_back(option);
        } else
            channels[k].push_back(option);
    }

    for (auto k : {"agc", "avc", "dispatch", "demand", "vpp"}) {
        auto& field = s["settings"][k][std::string(k) == "demand" ? "meter"
                                       : std::string(k) == "vpp"  ? "platform"
                                                                  : "channel"];
        const auto& options = std::string(k) == "vpp" ? s["platforms"] : channels[k];
        if (field == "" && options.size() == 1) field = options.front().at("value");
    }
}

Input sample(Json& s, const Json& d, const database::DeviceConfigRecords& records,
             const Reader& read, Millis now) {
    using namespace database;
    std::map<std::string, const CfgPointYcRow*> analog;
    std::map<std::string, const CfgPointYtRow*> controls;
    std::set<std::string> switches;
    for (const auto& p : records.points_yc)
        if (p.enabled) analog.emplace(p.point_id, &p);

    for (const auto& p : records.points_yx)
        if (p.enabled) switches.insert(p.point_id);

    for (const auto& p : records.points_yt)
        if (p.enabled) controls.emplace(p.point_id, &p);

    Millis first = now, last = 0, stamp = 0;
    auto age = d.at("max_age_ms").get<Millis>();
    const auto& e = s.at("settings").at("export");
    if (e.at("enabled") == true) age = std::min(age, Millis(e.at("timeout").get<double>() * 1000));

    auto fetch = [&](const std::string& kind, const std::string& id) {
        auto r = read(kind, id);
        stamp = r.at("timestamp").get<Millis>();
        check(r.at("quality") == 0 && stamp > 0 && stamp <= now && now - stamp <= age,
              "strategy_sample_invalid");

        if (s["timestamps"].count(id))
            check(stamp >= s["timestamps"][id], "strategy_clock_regressed");

        s["timestamps"][id] = stamp;
        first = std::min(first, stamp);
        last = std::max(last, stamp);
        return r.at("value");
    };

    auto yc = [&](const std::string& id, const std::string& unit) {
        check(analog.count(id) && analog.at(id)->unit == unit, "strategy_unit_mismatch");
        auto& point = *analog.at(id);
        auto v = fetch("yc", id);
        check(v.is_number() && v >= point.range_min && v <= point.range_max &&
                  (point.stale_after_ms <= 0 || now - stamp <= point.stale_after_ms),
              "strategy_sample_range");
        return v.get<double>();
    };

    auto yx = [&](const std::string& id) {
        check(switches.count(id) != 0, "strategy_status_unbound");
        auto v = fetch("yx", id);
        check(v.is_boolean() || v == 0 || v == 1, "strategy_status_invalid");
        return v == true || v == 1;
    };

    auto yt = [&](const std::string& id, const std::string& unit,
                  const std::string& owner) -> const CfgPointYtRow& {
        check(controls.count(id) != 0, "strategy_yt_unbound");
        auto& p = *controls.at(id);
        check(p.owner_device_id == owner && p.unit == unit && p.range_min <= 0 &&
                  p.range_max >= 0 && p.range_min < p.range_max,
              "strategy_yt_range");
        auto rules = Json::parse(p.feedback_json);

        check(rules.is_array() &&
                  std::any_of(
                      rules.begin(), rules.end(),
                      [&](const auto& r) {
                          if (!r.value("required", true) || r.count("expected") ||
                              !r.count("point_code"))
                              return false;
                          return std::any_of(analog.begin(), analog.end(), [&](const auto& item) {
                              auto& fb = *item.second;
                              return fb.owner_device_id == owner && fb.code == r.at("point_code") &&
                                     fb.unit == unit &&
                                     (!d.count("pv") || !d.at("pv").count("limit_set") ||
                                      d.at("pv").at("limit_set") != id ||
                                      fb.point_id == d.at("pv").at("limit_readback"));
                          });
                      }),
              "strategy_feedback_required");

        s["intervals"][id] = p.min_interval_ms;
        return p;
    };

    Input in;
    if (d.contains("emergency")) {
        const auto& di = d.at("emergency");

        check(std::any_of(records.points_yx.begin(), records.points_yx.end(),
                          [&](const auto& p) {
                              return p.enabled && p.point_id == di.at("point") &&
                                     p.owner_device_id == di.at("device");
                          }),
              "di_unbound");

        bool closed = yx(di.at("point"));
        power::interlock(s, closed, stamp);
        auto& signal = s["power"]["emergency"];
        if (di.contains("inverter_stopped"))
            signal["inverter"] = yx(di.at("inverter_stopped")) ? "已停机" : "未停机";

        if (di.contains("battery_tripped"))
            signal["battery"] = yx(di.at("battery_tripped")) ? "已脱扣" : "未脱扣";

        check(signal.at("triggered") != true || s.at("settings").at("di").at("enabled") != true,
              "di_interlocked");
    } else
        check(s.at("settings").at("di").at("enabled") == false, "di_unbound");

    bool connected = yx(d.at("connected"));
    s["power"]["gridConnected"] = connected;
    s["connectionTime"] = stamp;
    check(connected, "grid_disconnected");
    s["online"] = Json::object();
    if (d.contains("lc_online")) s["online"]["lcLoss"] = yx(d.at("lc_online"));
    if (d.contains("logger_online")) s["online"]["loggerLoss"] = yx(d.at("logger_online"));

    if (d.contains("transformers"))
        for (auto& t : d.at("transformers")) {
            auto meter = t.at("meter").get<std::string>();
            in.loads[meter] = yc(meter, "kW");
        }

    in.grid = yc(d.at("grid"), "kW");
    in.import_max = d.at("import_max");
    check(in.grid <= in.import_max, "grid_upper_bound_exceeded");

    if (s.at("settings").at("demand").at("enabled") == true) {
        check(s.at("settings").at("demand").at("meter") == d.at("energy"), "meter_changed");

        try {
            in.energy = yc(d.at("energy"), "kWh");
            check(in.energy >= 0, "invalid_energy");
            in.energy_time = stamp;
        } catch (const std::exception&) {
            if (s.at("settings").at("demand").at("instant") != true) throw;
            in.energy_time = 0;
        }
    }

    if (d.count("pv")) {
        auto& pv = d.at("pv");
        double actual = yc(pv.at("actual"), "kW");
        in.pv_rise = yc(pv.at("upper"), "kW") - actual;
        in.pv_drop = actual - yc(pv.at("lower"), "kW");
        check(in.pv_rise >= 0 && in.pv_drop >= 0, "pv_bounds_invalid");

        if (e.at("enabled") == true && e.at("pv") == true) {
            auto& solar = in.solar;
            check(yx(pv.at("remote")), "pv_interlocked");
            solar.point = pv.at("limit_set").get<std::string>();
            auto& target = yt(solar.point, "kW", pv.at("id"));
            solar.limit = yc(pv.at("limit_readback"), "kW");
            solar.minimum = std::max(target.range_min, pv.at("minimum").get<double>());
            solar.maximum = std::min(target.range_max, pv.at("maximum").get<double>());
            solar.step = pv.at("ramp_kw_s").get<double>() * s.at("cycleMs").get<double>() / 1000;
            solar.upper = actual + in.pv_rise;
            check(solar.limit >= solar.minimum && solar.limit <= solar.maximum,
                  "invalid_pv_readback");
        }
    }

    for (const auto& u : d.at("units")) {
        Unit x;
        x.id = u.at("id").get<std::string>();
        check(yx(u.at("remote")) && !yx(u.at("fault")) && !yx(u.at("bms_fault")),
              "unit_interlocked");
        x.actual = yc(u.at("p"), "kW");
        x.reactive = yc(u.at("q"), "kvar");
        check(analog.at(u.at("p"))->owner_device_id == x.id &&
                  analog.at(u.at("q"))->owner_device_id == x.id,
              "unit_binding_mismatch");
        x.soc = yc(u.at("soc"), "%");
        check(x.soc >= 0 && x.soc <= 100, "invalid_soc");
        double lo = u.at("soc_min"), hi = u.at("soc_max"), h = u.at("soc_hysteresis");
        auto& latch = s["socLocks"][x.id];
        if (latch.is_null()) latch = Json::object();
        bool no_charge = x.soc >= hi || (latch.value("charge", false) && x.soc > hi - h);
        bool no_discharge = x.soc <= lo || (latch.value("discharge", false) && x.soc < lo + h);
        latch = {{"charge", no_charge}, {"discharge", no_discharge}};
        x.p_point = u.at("p_set").get<std::string>();
        const auto& active = yt(x.p_point, "kW", x.id);
        double charge = std::min(yc(u.at("charge_max"), "kW"), yc(u.at("bms_charge_max"), "kW"));
        double discharge =
            std::min(yc(u.at("discharge_max"), "kW"), yc(u.at("bms_discharge_max"), "kW"));
        check(charge >= 0 && discharge >= 0, "negative_dynamic_limit");

        auto derate = [&](double distance) {
            return h > 0 ? std::clamp(distance / h, 0., 1.) : 1.;
        };

        x.low = no_charge || !yx(u.at("charge_allowed"))
                    ? 0
                    : std::max(active.range_min, -charge * derate(hi - x.soc));
        x.high = no_discharge || !yx(u.at("discharge_allowed"))
                     ? 0
                     : std::min(active.range_max, discharge * derate(x.soc - lo));
        x.kva = u.at("kva");
        x.capacity = u.at("capacity_kwh");
        x.ramp = u.at("ramp_kw_s").get<double>() * s.at("cycleMs").get<double>() / 1000;

        if (u.count("q_set")) {
            x.q_point = u.at("q_set").get<std::string>();
            const auto& reactive = yt(x.q_point, "kvar", x.id);
            x.q_low = std::max(reactive.range_min, yc(u.at("q_min"), "kvar"));
            x.q_high = std::min(reactive.range_max, yc(u.at("q_max"), "kvar"));
            check(x.q_low <= 0 && x.q_high >= 0, "invalid_q_limit");
        }

        in.units.push_back(x);
    }

    check(last - first <= d.at("skew_ms"), "strategy_sample_skew");
    in.time = first;
    return in;
}
}  // namespace ems::strategy
