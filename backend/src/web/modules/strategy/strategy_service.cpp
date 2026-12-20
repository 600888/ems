#include "strategy_service.h"

#include <common/core/time.h>

#include "stgy/power/power.h"
#include "stgy/strategy.h"
#include "web/modules/identity/application/authorization_service.h"
#include "web/platform/crypto.h"

namespace ems::web {
namespace {
void change(Json& state, const Json& b, const std::string& kind, const std::string& actor,
            strategy::Millis now) {
    if (kind == "configure") {
        fields(b, {"domain", "config_revision", "expected_control", "request_id", "kind", "section",
                   "value", "reason"});
        auto k = text(b, "section");
        if (k == "di")
            strategy::check(
                text(b, "reason", 256).find_first_not_of(" \t\r\n") != std::string::npos,
                "strategy_reason_required");
        else
            strategy::check(!b.contains("reason"), "invalid_strategy_payload");

        strategy::check(k != "manual", "manual_requires_control");
        strategy::validate(k, b.at("value"), state);
        const bool grid = k == "agc" || k == "avc";
        const auto& previous = state["settings"].at(k);
        const auto& next = b.at("value");
        if ((grid && state["control"] == "grid") ||
            ((k == "vpp" || k == "dispatch") && state["control"] == k)) {
            const auto* key = k == "vpp" ? "platform" : "channel";
            strategy::check(previous.at(key) == next.at(key), "active_channel_change");
        }

        // 修改需量限值不丢失当前计费窗口的正向电量基线。
        if (k == "demand" && (previous.at("meter") != next.at("meter") ||
                              previous.at("window") != next.at("window"))) {
            state.erase("window");
        }

        state["settings"][k] = b.at("value");
        state["available"] = false;

        if (k == "agc" || k == "avc" || k == "dispatch" || k == "vpp") {
            state["remote"].erase(k);
            state["beats"].erase(k);
        }

        if (k == "demand") state["budget"] = nullptr;
        if (k == "export") state.erase("hold");
        if (k == "backup") state.erase("charging");
        if (k == "socGrid") state.erase("protectionLocks");
        if (k == "di") state.erase("diActive");

        if (state.contains("lossState"))
            state["lossState"].erase(k == "dispatch" ? "dispatchLoss" : k);

        state["status"] = "配置已保存，等待策略进程读取";
    } else if (kind == "control") {
        fields(b, {"domain", "config_revision", "expected_control", "request_id", "kind", "source",
                   "reason", "manual", "platform"});
        strategy::check(text(b, "reason", 256).find_first_not_of(" \t\r\n") != std::string::npos,
                        "strategy_reason_required");
        strategy::control(state, b, actor, now);
        state["since"] = now;
    } else {
        fields(b, {"domain", "config_revision", "expected_control", "request_id", "kind", "section",
                   "channel", "sent_at", "power", "periods"});
        strategy::receive(state, b, actor, now);
    }
}
}  // namespace

DeviceResult execute_strategy(database::MySqlDatabaseContext& db, const std::string& path,
                              const Json& b, const Principal& actor, const core::CallContext& ctx) {
    const bool write = path != "/api/strategy/query";
    const auto kind = path.substr(std::string("/api/strategy/").size());
    if (!write) fields(b, {"domain"});
    if (!db.strategy) throw ApiError(503, "NotReady", "strategy_unavailable");

    DeviceRequest req(db, actor, ctx, write);
    const auto& principal = req.principal;
    principal.require("monitor.read");
    const auto station = req.station.at("device_id").get<std::string>();
    // 目前授权以站根为边界，不向只有单机权限的会话泄露全站数据。
    req.device(station);
    auto rows = take(db.strategy->list(*req.transaction, station, write, ctx));
    if (rows.empty()) rows.push_back({0, station, station});
    auto domain = b.count("domain") || write ? text(b, "domain") : rows.front().domain_id;
    Json domains = Json::array(), s;
    database::StrategyRow* selected = nullptr;
    for (auto& row : rows) {
        auto runtime = Json::parse(row.runtime_json);

        domains.push_back(
            {{"value", row.domain_id},
             {"label", runtime.value("label", row.domain_id == station
                                                  ? req.station.at("name").get<std::string>()
                                                  : row.domain_id)}});

        if (row.domain_id == domain) {
            selected = &row;
            s = strategy::initial(domain);
            s.update(runtime);
            s["settings"].update(Json::parse(row.settings_json));
        }
    }

    if (!selected) throw ApiError(404, "NotFound", "strategy_domain_not_found");

    auto now = core::now_utc_micros() / 1000;
    auto revision = req.station.at("config_revision").get<std::int64_t>();
    std::string zone = req.station.at("timezone");
    s["zone"] = zone.empty() ? "Asia/Shanghai" : zone;

    if (s.value("revision", std::int64_t(-1)) != revision || req.station.at("enabled") == 0)
        s["available"] = false;

    try {
        strategy::expire(s, now);
        strategy::refresh(s, now);

        if (write) {
            const bool config = kind == "configure";
            principal.require(config ? "device.write" : "command.yt");
            if (text(b, "kind") != kind)
                throw ApiError(422, "InvalidArgument", "strategy_kind_mismatch");

            auto id = text(b, "request_id");
            strategy::check(id.find_first_not_of("0123456789abcdefABCDEF-") == std::string::npos &&
                                id.size() >= 16,
                            "invalid_request_id");
            auto hash = sha256(b.dump());
            auto old = take(db.strategy->find(*req.transaction, id, ctx));
            if (old) {
                if (old->actor_id != principal.subject_id || old->payload_hash != hash)
                    throw ApiError(409, "Conflict", "strategy_request_conflict");
            } else {
                if (text(b, "config_revision") != std::to_string(revision) ||
                    !b.count("expected_control") || b.at("expected_control") != s["control"])
                    throw ApiError(409, "Conflict", "config_revision_mismatch");
                if (!s.at("pending").empty() && kind != "intent")
                    throw ApiError(409, "Conflict", "strategy_command_pending");

                change(s, b, kind, principal.subject_id, now);
                strategy::refresh(s, now);
                req.changed = config;

                // 分项变更不撤销其他调度域的接管，也不能跳过未核验的工程修改。
                if (config) {
                    for (auto& item : rows) {
                        auto other = Json::parse(item.runtime_json);
                        if (!other.value("pending", Json::array()).empty())
                            throw ApiError(409, "Conflict", "strategy_command_pending");
                        if (other.value("revision", std::int64_t(-1)) != revision) continue;

                        if (&item == selected)
                            s["revision"] = revision + 1;
                        else {
                            other["revision"] = revision + 1;
                            other["available"] = false;
                            item.runtime_json = other.dump();
                            take(db.strategy->save(*req.transaction, item, ctx));
                        }
                    }
                }

                auto runtime = s;
                runtime.erase("settings");
                selected->settings_json = s.at("settings").dump();
                selected->runtime_json = runtime.dump();
                take(db.strategy->save(*req.transaction, *selected, ctx));
                take(db.strategy->remember(*req.transaction, {0, id, principal.subject_id, hash},
                                           ctx));
                if (!db.audit) throw ApiError(503, "Unavailable", "audit_unavailable");

                database::AuditRecord event;
                event.event_id = random_token();
                event.actor_user_id = principal.subject_id;
                event.action = "strategy." + kind;
                event.resource_type = "strategy";
                event.resource_id = domain;
                event.outcome = "success";
                event.request_id = id;
                event.occurred_at = identity_time();

                event.details = Json{
                    {"section", b.value("section", "")},
                    {"control", s["control"]},
                    {"reason", b.value("reason", "")},
                    {"request_hash",
                     hash}}.dump();

                take(db.audit->append(*req.transaction, event, ctx));
            }
        }
    } catch (const std::invalid_argument& e) {
        throw ApiError(422, "InvalidArgument", e.what());
    } catch (const Json::exception&) {
        throw ApiError(422, "InvalidArgument", "invalid_strategy_payload");
    }

    auto can = [&](const char* permission) {
        return principal.permissions.count("*") || principal.permissions.count(permission);
    };

    Json out = {{"station", req.station.at("name")},
                {"domains", domains},
                {"time", now},
                {"canConfigure", can("device.write")},
                {"canControl", can("command.yt")}};
    for (auto key : {"domain", "zone", "settings", "control", "task", "ready", "channels",
                     "platforms", "trends", "records", "budget", "status"})
        out[key] = s.at(key);

    out["power"] = strategy::power::view(s, now);
    return req.finish({std::move(out)});
}
}  // namespace ems::web
