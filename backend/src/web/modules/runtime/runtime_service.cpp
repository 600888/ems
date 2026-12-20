#include "runtime_service.h"

#include <common/core/time.h>
#include <rtdb/client/point_client.h>

#include <algorithm>
#include <cmath>

#include "dashboard.h"
#include "web/modules/history/history_service.h"
#include "web/modules/identity/application/authorization_service.h"

namespace ems::web {
namespace {
Json read_sample(const std::string& id, const std::string& kind,
                 const RuntimeService::ReadPoint& reader, const core::CallContext& ctx,
                 std::int64_t stale_ms) {
    Json result = {{"sample", nullptr}, {"quality", "missing"}};
    auto read = reader(kind, id, ctx);
    if (!core::is_ok(read)) {
        if (core::error_of(read).code != core::ErrorCode::NotFound) fail(core::error_of(read));
        return result;
    }

    const auto sample = Json::parse(core::value_of(read), nullptr, false);
    if (sample.is_discarded()) throw ApiError(503, "CorruptData", "invalid_realtime_sample");
    if (!sample.contains("value") || !sample.contains("timestamp") || !sample.contains("quality"))
        throw ApiError(503, "CorruptData", "invalid_realtime_sample");

    const auto now = core::now_utc_micros() / 1000;
    const auto timestamp = sample.at("timestamp").get<std::int64_t>();
    const bool stale =
        timestamp <= 0 || timestamp > now + 300000 || (stale_ms > 0 && now - timestamp > stale_ms);
    result["sample"] = {{"value", sample.at("value")},
                        {"timestamp", timestamp},
                        {"quality_code", sample.at("quality")}};

    for (const auto* key : {"command_id", "command_status", "command_reason", "value_role"})
        if (sample.contains(key)) result["sample"][key] = sample.at(key);

    result["quality"] = stale ? "stale" : sample.at("quality") == 0 ? "good" : "invalid";
    return result;
}

Json point_sample(const Json& point, const std::string& kind,
                  const RuntimeService::ReadPoint& reader, const core::CallContext& ctx,
                  bool device_enabled, int default_stale_ms) {
    const auto stale = point.value("stale_after_ms", 60000);
    Json result = {{"sample", nullptr}, {"quality", "disabled"}};
    if (point.at("enabled") != 0 && device_enabled)
        result = read_sample(point.at("point_id"), kind, reader, ctx,
                             stale > 0 ? stale : default_stale_ms);

    result["definition"] = public_row(point);
    return result;
}

RuntimeService::ReadPoint open_reader(const RuntimeOptions& options, const MonitorCatalog& catalog,
                                      const core::CallContext& ctx) {
    if (catalog.runtime->scope().code != options.scope_code)
        throw ApiError(503, "NotReady", "realtime_scope_mismatch");

    auto realtime = take(rtdb::PointClient::open(options.realtime_config, catalog.runtime, ctx));
    return [realtime = std::move(realtime)](const auto& kind, const auto& id, const auto& context) {
        return realtime->readPointJson(kind, id, context);
    };
}
}  // namespace

RuntimeService::RuntimeService(database::MySqlDatabaseContext database, RuntimeOptions options,
                               ReadPoint reader, ReadHistory history_reader)
    : database_(std::move(database)),
      options_(std::move(options)),
      reader_(std::move(reader)),
      history_reader_(std::move(history_reader)) {
    if (!options_.realtime_config.empty()) {
        auto opened = rtdb::CommandClient::open(
            options_.realtime_config, {rtdb::ScopeKind::Station, options_.scope_code},
            options_.command_endpoint, core::make_call_context(std::chrono::seconds(2)));
        if (core::is_ok(opened)) command_client_ = core::value_of(opened);
    }
}

std::shared_ptr<const MonitorCatalog> RuntimeService::catalog(const DeviceRequest& request) {
    const auto& ctx = request.context;
    const auto station_id = request.station.at("device_id").get<std::string>();
    const auto revision = std::to_string(request.station.at("config_revision").get<std::int64_t>());
    std::unique_lock lock(catalog_mutex_, std::defer_lock);
    if (!lock.try_lock_until(ctx.deadline) || core::has_expired(ctx))
        throw ApiError(504, "DeadlineExceeded", "deadline_exceeded", "NotApplicable");

    if (catalog_ && catalog_station_id_ == station_id &&
        catalog_->runtime->configVersion() == revision &&
        catalog_->runtime->scope().code == request.station.at("code"))
        return catalog_;

    auto records = take(database_.device_config->load_configuration(*request.transaction, ctx));
    auto current = std::make_shared<MonitorCatalog>(records);

    catalog_station_id_ = station_id;
    catalog_ = std::move(current);
    return catalog_;
}

DeviceResult RuntimeService::execute(const std::string& path, const Json& body,
                                     const Principal& actor, const core::CallContext& ctx) {
    if (path == "/api/audit/list") {
        fields(body, {"page", "page_size"});
        auto tx = take(database_.database->begin(ctx));
        auto principal = AuthorizationService::recheck(database_, *tx, actor, ctx);
        principal.require("audit.read");
        const int page = body.value("page", 1), size = body.value("page_size", 20);
        if (page < 1 || page > 10000 || size < 1 || size > 100)
            throw ApiError(400, "InvalidArgument", "pagination_bounds");
        if (!database_.audit) throw ApiError(503, "NotReady", "audit_unavailable");

        const auto rows = take(database_.audit->list(*tx, (page - 1) * size, size + 1, ctx));
        Json items = Json::array();
        for (const auto& row : rows) {
            if (items.size() == static_cast<std::size_t>(size)) break;
            items.push_back({{"event_id", row.event_id},
                             {"action", row.action},
                             {"actor", row.actor_user_id.value_or("")},
                             {"target", row.resource_id.value_or("")},
                             {"outcome", row.outcome},
                             {"reason", row.reason.value_or("")},
                             {"occurred_at", row.occurred_at},
                             {"request_id", row.request_id}});
        }

        AuthorizationService::recheck(database_, *tx, actor, ctx);
        take(tx->commit(ctx));
        return {{{"items", items}, {"has_more", rows.size() > static_cast<std::size_t>(size)}}};
    }

    if (path == "/api/history/query")
        return HistoryService(database_, history_reader_, options_.timeseries_config)
            .execute(body, actor, ctx);

    DeviceRequest request(database_, actor, ctx, false);
    if (path == "/api/monitor/dashboard") {
        request.principal.require("monitor.read");
        fields(body, {"device_id", "bindings"});
        const auto station = request.station.at("device_id").get<std::string>();
        if (text(body, "device_id") != station) throw ApiError(404, "NotFound", "device_not_found");

        request.device(station);
        const auto current = catalog(request);
        auto reader = reader_;
        auto metrics = dashboard_metrics(
            *current, body.value("bindings", Json::object()), [&](const rtdb::RuntimePoint& point) {
                if (!reader) reader = open_reader(options_, *current, ctx);
                return read_sample(point.point_id.value(), "yc", reader, ctx, point.stale_after_ms);
            });
        return request.finish({{{"station_device_id", station},
                                {"metrics", std::move(metrics)},
                                {"queried_at_ms", core::now_utc_micros() / 1000}}});
    }

    const auto owner = request.device(text(body, "device_id"));

    auto commands = [&] {
        if (command_client_) return command_client_;

        auto opened = rtdb::CommandClient::open(options_.realtime_config,
                                                {rtdb::ScopeKind::Station, options_.scope_code},
                                                options_.command_endpoint, ctx);
        if (!core::is_ok(opened)) fail(core::error_of(opened));
        return core::value_of(opened);
    };

    if (path == "/api/commands/submit") {
        fields(body, {"device_id", "point_id", "point_type", "value", "reason", "intent_id",
                      "expires_at_ms"});
        const auto kind = text(body, "point_type", 2);
        if (kind != "yk" && kind != "yt") throw ApiError(422, "InvalidArgument", "command_type");

        request.principal.require(kind == "yk" ? "command.yk" : "command.yt");
        const auto point = request.one(point_table(kind), "point_id", text(body, "point_id"));
        if (point.at("owner_device_id") != owner.at("device_id"))
            throw ApiError(404, "NotFound", "point_not_found");
        if (point.at("enabled") == 0 || owner.at("enabled") == 0)
            throw ApiError(422, "InvalidArgument", "command_disabled");

        if (kind == "yt" && database_.strategy) {
            const auto rows = take(database_.strategy->list(
                *request.transaction, request.station.at("device_id"), true, ctx));
            for (const auto& row : rows) {
                const auto state = Json::parse(row.runtime_json);
                if (!state.value("armed", false)) continue;

                for (const auto& id : state.value("outputs", Json::array()))
                    if (id == point.at("point_id"))
                        throw ApiError(409, "Conflict", "strategy_point_reserved");
            }
        }

        const auto& intent = text(body, "intent_id", 128);
        if (!body.at("value").is_number() || !std::isfinite(body.at("value").get<double>()))
            throw ApiError(422, "InvalidArgument", "command_value");

        const auto now = core::now_utc_micros() / 1000;
        if (body.contains("expires_at_ms") && !body.at("expires_at_ms").is_number_integer())
            throw ApiError(422, "InvalidArgument", "invalid_command_deadline");

        const auto expires_at = body.value("expires_at_ms", now + 3000);
        if (expires_at <= 0 || expires_at > now + 3000)
            throw ApiError(422, "InvalidArgument", "invalid_command_deadline");

        auto submitted = commands()->submitCommand(
            {intent, point.at("point_id").get<std::string>(), body.at("value").get<double>(),
             request.station.at("config_revision").get<std::int64_t>(), expires_at},
            ctx);
        if (!core::is_ok(submitted)) fail(core::error_of(submitted));
        return {{{"intent_id", intent}, {"status", "accepted"}}, Json::object(), 202};
    }

    if (path == "/api/commands/query") {
        fields(body, {"device_id", "intent_id"});
        if (!request.principal.permissions.count("command.yk") &&
            !request.principal.permissions.count("command.yt") &&
            !request.principal.permissions.count("*"))
            throw ApiError(403, "PermissionDenied", "command_read_denied");

        const auto& intent = text(body, "intent_id", 128);
        auto read = commands()->readCommand(intent, ctx);
        if (!core::is_ok(read)) fail(core::error_of(read));
        const auto& record = core::value_of(read);
        const auto row = Json{{"point_id", record.request.point_id},
                              {"status", record.status},
                              {"reason", record.reason},
                              {"updated_at_ms", record.updated_at_ms}};
        // 命令所属点必须属于请求可见的设备，避免越权探测其他设备的意图。
        const auto point_id = row.value("point_id", "");
        bool owned = false;
        for (const auto* kind : {"yk", "yt"}) {
            try {
                owned =
                    request.one(point_table(kind), "point_id", point_id).at("owner_device_id") ==
                    owner.at("device_id");
                break;
            } catch (const ApiError& error) {
                if (error.status != 404) throw;
            }
        }

        if (!owned) throw ApiError(404, "NotFound", "intent_not_found", "NotApplicable");

        return {
            {// 终态：Succeeded/Failed/Expired/Rejected；中间态：Pending/Queued/Executing/Acked/Unknown。
             {"intent_id", intent},
             {"status", row.at("status")},
             {"reason", row.value("reason", "")},
             {"updated_at_ms", row.value("updated_at_ms", 0)}}};
    }

    if (path != "/api/monitor/points") throw ApiError(404, "NotFound", "route_not_found");

    request.principal.require("monitor.read");
    fields(body, {"device_id", "point_type", "page", "page_size"});
    const auto kind = text(body, "point_type", 2);
    auto q = page_query(point_table(kind), body, {});
    q.filters = {{"owner_device_id", owner.at("device_id")}};
    auto result = request.query(q);
    const bool device_enabled = owner.at("enabled").get<int>() != 0;
    const bool needs_samples =
        device_enabled && std::any_of(result.at("items").begin(), result.at("items").end(),
                                      [](const auto& point) { return point.at("enabled") != 0; });
    auto reader = reader_;
    if (!reader && needs_samples) reader = open_reader(options_, *catalog(request), ctx);
    Json items = Json::array();
    for (const auto& point : result.at("items"))
        items.push_back(point_sample(point, kind, reader, ctx, device_enabled,
                                     request.station.value("default_stale_after_ms", 60000)));

    result["items"] = std::move(items);
    result["page"] = body.value("page", 1);
    result["page_size"] = q.limit;
    return request.finish({result});
}
}  // namespace ems::web
