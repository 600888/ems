#include "runner.h"

#include <common/core/time.h>

#include <algorithm>
#include <random>
#include <stdexcept>

namespace ems::strategy {
std::string unique_id() {
    thread_local std::mt19937_64 gen(std::random_device{}());
    std::string id;
    for (int i = 0; i < 2; ++i) {
        auto n = gen();
        for (int j = 0; j < 16; ++j, n >>= 4) id += "0123456789abcdef"[n & 15];
    }

    return id;
}

namespace {
using namespace database;

template <class T>
T unwrap(core::Result<T> r) {
    if (!core::is_ok(r)) throw std::runtime_error(core::error_of(r).message);
    return std::move(std::get<0>(r));
}

void alarm(MySqlDatabaseContext& db, ITransaction& tx, const CfgDeviceRow& root, Json& s,
           bool issue, Millis now, const core::CallContext& ctx) {
    if (issue == (s.count("alarmId") != 0)) return;

    AlarmChange event;
    event.event_id = core::EventId(unique_id());
    event.event_time_us = now * 1000;
    event.station_id = core::StationId(root.device_id);
    event.device_id = core::DeviceId(root.device_id);
    event.detail = s.at("status").get<std::string>();

    if (issue) {
        s["alarmId"] = unique_id();
        AlarmOccurrence occurrence;
        occurrence.active_key = "strategy:" + s.at("domain").get<std::string>();
        occurrence.alarm_code = "STRATEGY_LIMIT";
        occurrence.name = "策略运行受限 · " + s.at("label").get<std::string>();
        occurrence.device_name = root.name;
        occurrence.device_path = root.path;
        occurrence.trigger_summary = event.detail;
        event.change = occurrence;
    } else
        event.change = AlarmRecovery{};

    event.alarm_id = model::AlarmId(s.at("alarmId").get<std::string>());
    unwrap(db.alarms->apply(tx, event, ctx));
    if (!issue) s.erase("alarmId");
}

Order decode(const Json& p) {
    return {p.at("id"), p.at("point"), p.at("value"), p.at("revision"), p.at("expires")};
}

bool reconcile(Json& s, ITransaction& tx, const Plant& plant, Millis now) {
    Json pending = Json::array();
    bool failed = false;
    for (auto p : s.at("pending")) {
        auto cmd = decode(p);
        auto status = plant.status(tx, cmd);
        if (status == "Succeeded")
            s["lastSuccess"] = s.value("lastSent", now);
        else if (status == "Rejected" || status == "Failed" || status == "Expired")
            failed = true;
        else {
            p["status"] = status;
            pending.push_back(p);
        }
    }

    s["pending"] = pending;

    if (failed) {
        s["control"] = nullptr;
        s["task"] = nullptr;
        s["remote"] = Json::object();
        s["failed"] = true;
        s["status"] = "设备拒绝、失败或超时，已停发，请重新接管";
        return false;
    }

    if (!pending.empty()) {
        s["status"] = pending.front().at("expires") <= now ? "命令结果未知，停止下发并等待核验"
                                                           : "等待设备反馈";
        return false;
    }

    return true;
}
}  // namespace

std::size_t cycle(database::MySqlDatabaseContext& db, const Json& cfg, const std::string& owner,
                  const Plant& plant, Millis now, const core::CallContext& ctx) {
    auto tx = unwrap(db.database->begin(ctx));
    DeviceQuery query;
    query.filters = {{"node_kind", "station"}};
    query.for_share = true;
    query.limit = 2;
    auto roots = unwrap(db.device_management->query(*tx, query, ctx));
    check(roots.rows.size() == 1, "unique_station_required");
    const auto& root = std::get<CfgDeviceRow>(roots.rows.front());
    check(cfg.at("station_id") == root.device_id, "strategy_station_mismatch");
    auto rows = unwrap(db.strategy->list(*tx, root.device_id, true, ctx));
    // 先在域行登记待核验目标，进程即使在提交和交接之间崩溃也不会重发。
    std::vector<Order> batch;
    for (auto& d : cfg.at("domains")) {
        auto id = d.at("id").get<std::string>();
        StrategyRow row{0, root.device_id, id};
        for (auto& current : rows)
            if (current.domain_id == id) row = current;

        auto s = initial(id);
        s.update(Json::parse(row.runtime_json));
        s["settings"].update(Json::parse(row.settings_json));
        if (s.value("owner", "") != owner && s.value("lease", Millis(0)) > now) continue;

        int duration = cfg.at("cycle_ms");
        if (s.value("tick", Millis(0)) > now) throw std::runtime_error("strategy_clock_regressed");

        s["owner"] = owner;
        s["lease"] = now + std::max(5000, 4 * duration);
        s["cycleMs"] = duration;
        s["freshMs"] = std::min(d.at("max_age_ms").get<int>(), 3 * duration);
        s["zone"] = root.timezone.empty() ? "Asia/Shanghai" : root.timezone;
        s["available"] = false;
        s["tick"] = now;

        if (s.value("revision", Millis(-1)) != root.config_revision || !s.count("binding") ||
            s["binding"] != d || s.value("armed", false) != cfg.at("enable_output").get<bool>()) {
            s["task"] = nullptr;
            s["control"] = nullptr;
            s["beats"] = Json::object();
            s["remote"] = Json::object();
            s.erase("window");
            s.erase("hold");
            s.erase("timestamps");
            s.erase("originalLimit");

            for (auto key : {"lossState", "diActive", "sampleTime", "connectionTime", "charging",
                             "protectionLocks"})
                s.erase(key);

            auto events = s["power"]["events"];
            s["power"] = initial(id)["power"];
            s["power"]["events"] = std::move(events);
            s["revision"] = root.config_revision;
            s["armed"] = cfg.at("enable_output");
        }

        bind_domain(s, d);
        bool problem = false;
        try {
            expire(s, now);

            if (reconcile(s, *tx, plant, now)) {
                check(root.enabled != 0, "station_disabled");
                auto input = plant.sample(*tx, s, d, now);
                check(input.time > s.value("lastSuccess", Millis(0)), "awaiting_fresh_feedback");
                auto commands = advance(s, input, now);
                if (cfg.at("enable_output") != true) {
                    s["available"] = false;
                    s["status"] = "仅监视，设备输出未启用";
                } else if (s.value("failed", false)) {
                    s["status"] = "上次命令失败，请核实后重新接管";
                    problem = true;
                } else if (!commands.empty()) {
                    bool deferred = false;
                    for (auto& p : commands) {
                        auto interval = std::max(duration, s["intervals"].value(p.point, 0));
                        auto& protection = s.at("settings").at("export");
                        if (protection.at("enabled") == true)
                            interval = std::max(
                                interval, int(protection.at("interval").get<double>() * 1000));

                        if (now - s.value("lastSent", Millis(0)) < interval) {
                            s["status"] = "等待最小调节间隔";
                            deferred = true;
                            break;
                        }
                    }

                    if (!deferred)
                        for (const auto& p : commands) {
                            Order order{unique_id(), p.point, p.value, root.config_revision,
                                        now + std::min(3000, s["freshMs"].get<int>())};

                            s["pending"].push_back({{"id", order.id},
                                                    {"point", order.point},
                                                    {"value", order.value},
                                                    {"revision", order.revision},
                                                    {"expires", order.expires}});

                            batch.push_back(order);
                            s["lastSent"] = now;
                        }
                }

                problem = problem || s.value("socWarning", false) || s.value("gap", 0.) > 1e-6 ||
                          s.value("exportGap", 0.) > 1e-6 ||
                          (s.at("status") != "监视中" && s.at("status") != "目标在死区内" &&
                           s.at("status") != "等待设备反馈" &&
                           s.at("status") != "等待最小调节间隔" && cfg.at("enable_output") == true);
            } else {
                // 未决命令阻止再次下发，急停输入仍需采样并及时撤销接管。
                if (root.enabled && d.contains("emergency")) plant.sample(*tx, s, d, now);
                problem = s["status"] != "等待设备反馈";
            }
        } catch (const std::invalid_argument& error) {
            s["available"] = false;
            problem = true;
            s["status"] = std::string("策略暂停 · ") + error.what();
        } catch (const std::exception&) {
            s["available"] = false;
            problem = true;
            s["status"] = "策略暂停，请检查实时服务、命令状态及点位绑定";
        }

        alarm(db, *tx, root, s, problem, now, ctx);
        row.settings_json = s.at("settings").dump();
        s.erase("settings");
        row.runtime_json = s.dump();
        unwrap(db.strategy->save(*tx, row, ctx));
    }

    unwrap(tx->commit(ctx));

    for (const auto& command : batch) {
        check(!core::has_expired(ctx) && core::now_utc_micros() / 1000 < command.expires,
              "strategy_cycle_expired");
        plant.send(command);
    }

    return batch.size();
}
}  // namespace ems::strategy
