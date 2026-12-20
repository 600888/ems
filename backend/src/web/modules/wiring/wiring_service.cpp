#include "wiring_service.h"

#include <map>

#include "document.h"
#include "web/platform/crypto.h"

namespace ems::web {
using namespace database;

namespace {
using Ids = std::set<std::string>;
using Lookup = std::map<std::string, WiringReference>;
const std::map<std::string, Ids> units = {{"并网有功", {"MW", "kW", "W"}},
                                          {"有功", {"MW", "kW", "W"}},
                                          {"并网无功", {"Mvar", "kvar", "var"}},
                                          {"无功", {"Mvar", "kvar", "var"}},
                                          {"电网频率", {"Hz"}},
                                          {"电压", {"kV", "V"}},
                                          {"全站 SOC", {"%"}},
                                          {"SOC", {"%"}},
                                          {"负载率", {"%"}},
                                          {"今日充电量", {"MWh", "kWh", "Wh"}},
                                          {"今日放电量", {"MWh", "kWh", "Wh"}}};

void check_bindings(DeviceRequest& req, const Json& doc, WiringCheck& check) {
    Ids devices, yc, yx;
    for (const auto& n : doc.at("nodes")) {
        for (const auto& b : n.at("bindings")) {
            devices.insert(b.at("device").get<std::string>());
            (b.at("type") == "yc" ? yc : yx).insert(b.at("point").get<std::string>());
        }
    }

    auto load = [&](WiringSource source, const Ids& ids, Lookup& dest) {
        if (ids.empty()) return;
        for (const auto& ref :
             take(req.database.wiring->references(*req.transaction, source, ids, req.context)))
            dest.emplace(ref.id, ref);
    };

    Lookup owners, analog, digital;
    for (int depth = 0; depth <= 8 && !devices.empty(); ++depth) {
        load(WiringSource::Device, devices, owners);
        Ids next;
        for (const auto& id : devices) {
            auto it = owners.find(id);
            if (it != owners.end() && it->second.info != "station" && !it->second.parent.empty() &&
                !owners.count(it->second.parent))
                next.insert(it->second.parent);
        }

        devices = std::move(next);
    }

    load(WiringSource::Yc, yc, analog);
    load(WiringSource::Yx, yx, digital);
    int index = 0;
    for (const auto& n : doc.at("nodes")) {
        auto prefix = "/nodes/" + std::to_string(index++) + "/bindings/";
        auto id = n.at("id").get<std::string>();
        for (const auto& [key, b] : n.at("bindings").items()) {
            auto path = prefix + key;
            const auto device = b.at("device").get<std::string>();
            auto cursor = owners.find(device);
            bool enabled = true, station = false;
            for (int depth = 0; depth <= 8 && cursor != owners.end(); ++depth) {
                const auto& ref = cursor->second;
                enabled = enabled && ref.enabled;

                if (ref.info == "station") {
                    station = ref.id == req.station.at("device_id");
                    break;
                }

                cursor = owners.find(ref.parent);
            }

            if (!station) {
                check.issue("wiring_device_unresolved", path + "/device", id);
                continue;
            }

            auto& points = b.at("type") == "yc" ? analog : digital;
            auto it = points.find(b.at("point").get<std::string>());
            if (it == points.end() || it->second.parent != device) {
                check.issue("wiring_point_unresolved", path + "/point", id);
                continue;
            }

            if (!enabled || !it->second.enabled)
                check.issue("wiring_disabled", path + "/point", id, true);

            auto expected = units.find(key);
            if (expected != units.end()) {
                if (it->second.info.empty())
                    check.issue("wiring_unit_missing", path + "/point", id, true);
                else if (!expected->second.count(it->second.info))
                    check.issue("wiring_unit", path + "/point", id);
            }
        }
    }
}

std::string timestamp(std::string value) {
    if (value.size() < 19) throw ApiError(503, "CorruptData", "wiring_document_corrupt");

    value[10] = 'T';
    return value + "Z";
}

void audit(DeviceRequest& req, const std::string& action, const Json& doc,
           const WiringCheck& check) {
    if (!req.database.audit) throw ApiError(503, "Unavailable", "audit_unavailable");

    AuditRecord event;
    event.event_id = random_token();
    event.actor_user_id = req.principal.subject_id;
    event.action = "wiring." + action;
    event.resource_type = "wiring_diagram";
    event.resource_id = doc.at("id").get<std::string>();
    event.outcome = "success";
    event.request_id = req.context.trace_id.empty() ? random_token() : req.context.trace_id;
    event.occurred_at = identity_time();

    event.details = Json{{"station_device_id", req.station.at("device_id")},
                         {"nodes", doc.at("nodes").size()},
                         {"wires", doc.at("wires").size()},
                         {"bindings", check.bindings}}
                        .dump();

    auto status = req.database.audit->append(*req.transaction, event, req.context);
    if (!core::is_ok(status)) throw ApiError(503, "Unavailable", "audit_unavailable");
}

int page_arg(const Json& body, const char* key, int fallback, int maximum) {
    if (!body.contains(key)) return fallback;

    const auto& n = body.at(key);
    if (!n.is_number_integer() || n < 1 || n > maximum)
        throw ApiError(400, "InvalidArgument", "pagination_bounds");

    return n.get<int>();
}
}  // namespace

DeviceResult execute_wiring(AuthorizationService& auth, const std::string& path, const Json& body,
                            const Principal& actor, const core::CallContext& ctx) {
    const bool list = path == "/api/wiring/list", detail = path == "/api/wiring/detail",
               validate = path == "/api/wiring/validate", save = path == "/api/wiring/save",
               remove = path == "/api/wiring/delete";
    if (list)
        fields(body, {"page", "page_size"});
    else if (detail)
        fields(body, {"drawing_id"});
    else if (validate)
        fields(body, {"document", "expected_config_revision"});
    else if (save)
        fields(body, {"document", "expected_config_revision", "expected_edit_token"});
    else if (remove)
        fields(body, {"drawing_id", "expected_edit_token"});
    else
        throw ApiError(404, "NotFound", "route_not_found");

    Json doc;
    WiringCheck check;
    std::string id;
    if (save || validate) {
        if (!body.contains("document"))
            throw ApiError(400, "InvalidArgument", "invalid_json_or_field_type");

        doc = body.at("document");
        check = check_document(doc);
        if (check.valid) id = doc.at("id").get<std::string>();
    } else if (!list) {
        id = text(body, "drawing_id", 36);
        if (!drawing_id_valid(id)) throw ApiError(400, "InvalidArgument", "wiring_id");
    }

    auto& db = auth.db;
    if (!db.wiring) throw ApiError(503, "NotReady", "wiring_unavailable");

    DeviceRequest req(db, actor, ctx, save || remove);
    req.principal.require("monitor.read");
    if (!list && !detail) req.principal.require("device.write");
    const auto station = req.station.at("device_id").get<std::string>();
    req.device(station);
    const bool edit =
        req.principal.permissions.count("device.write") || req.principal.permissions.count("*");
    auto& repo = *db.wiring;
    auto& tx = *req.transaction;
    Json result = {{"station_device_id", station}, {"can_edit", edit}};
    if (list) {
        int page = page_arg(body, "page", 1, 500000), size = page_arg(body, "page_size", 20, 100);
        auto rows = take(repo.list(tx, station, (page - 1) * size, size, ctx));
        Json items = Json::array();
        for (const auto& row : rows.items)
            items.push_back({{"drawing_id", row.drawing_id},
                             {"name", row.name},
                             {"updated_at", timestamp(row.updated_at)}});

        result.update(
            {{"items", items}, {"total", rows.total}, {"page", page}, {"page_size", size}});
        return req.finish({result});
    }

    if (save || validate) req.expect_revision(body);

    if (validate) {
        if (check.valid) check_bindings(req, doc, check);
        return req.finish({{{"valid", check.valid}, {"issues", check.issues}}});
    }

    auto require_valid = [&] {
        if (!check.valid)
            throw ApiError(422, "InvalidArgument", "wiring_invalid", "NotApplied", check.issues);
    };

    require_valid();
    const bool create = save && !body.contains("expected_edit_token");
    const auto expected = !create && !detail ? text(body, "expected_edit_token", 64) : "";

    auto token = [&](const Json& value) {
        return hmac_sha256(auth.edit_key, "wiring:" + station + ":" + value.dump());
    };

    auto existing = take(repo.find(tx, station, id, !detail, ctx));
    WiringRow row;
    if (create) {
        if (existing) throw ApiError(409, "Conflict", "wiring_id_conflict");

        row.station_device_id = station;
        row.drawing_id = id;
        row.created_by = req.principal.subject_id;
        row.created_at = identity_time();
    } else {
        if (!existing) throw ApiError(404, "NotFound", "wiring_not_found");

        row = std::move(*existing);
        WiringCheck prior;
        auto current = read_document(row, prior);
        if (!detail && !secure_equal(expected, token(current)))
            throw ApiError(409, "Conflict", "edit_conflict");

        if (remove) {
            take(repo.erase(tx, station, id, ctx));
            audit(req, "delete", current, prior);
            return req.finish({{{"drawing_id", id}, {"deleted", true}}});
        }

        if (detail) {
            doc = std::move(current);
            check = std::move(prior);
        }
    }

    check_bindings(req, doc, check);

    if (save) {
        require_valid();
        row.name = doc.at("name").get<std::string>();
        row.document = doc.dump();
        row.updated_at = identity_time();
        row.updated_by = req.principal.subject_id;
        if (!take(repo.save(tx, row, create, ctx)))
            throw ApiError(409, "Conflict", "wiring_name_conflict");

        audit(req, create ? "create" : "update", doc, check);
    }

    result["updated_at"] = timestamp(row.updated_at);
    result["edit_token"] = edit ? Json(token(doc)) : Json(nullptr);
    result["document"] = std::move(doc);
    result["issues"] = std::move(check.issues);
    return req.finish({std::move(result), Json::object(), create ? 201 : 200});
}
}  // namespace ems::web
