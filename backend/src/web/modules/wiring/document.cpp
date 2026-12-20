#include "document.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace ems::web {
Json parse_wiring(std::string_view body) {
    std::vector<std::set<std::string>> keys;
    return Json::parse(
        body.begin(), body.end(), [&](int depth, Json::parse_event_t event, Json& value) {
            using Event = Json::parse_event_t;
            if (depth > 12) throw ApiError(400, "InvalidArgument", "invalid_json_or_field_type");
            if (event == Event::object_start) keys.emplace_back();
            if (event == Event::object_end) keys.pop_back();
            if (event == Event::key && !keys.back().insert(value.get<std::string>()).second)
                throw ApiError(400, "InvalidArgument", "duplicate_json_key");

            return true;
        });
}

bool drawing_id_valid(const std::string& id) {
    if (id.size() != 36) return false;

    for (size_t i = 0; i < id.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (id[i] != '-') return false;
        } else if (!(id[i] >= '0' && id[i] <= '9') && !(id[i] >= 'a' && id[i] <= 'f'))
            return false;
    }

    return true;
}

void WiringCheck::issue(const std::string& reason, const std::string& path, const std::string& id,
                        bool warning) {
    Json item = {{"reason", reason}, {"severity", warning ? "warning" : "error"}, {"path", path}};
    if (!id.empty()) item[path.rfind("/wires/", 0) == 0 ? "wire_id" : "node_id"] = id;
    issues.push_back(std::move(item));
    if (!warning) valid = false;
}

namespace {
using Names = std::set<std::string>;
const std::map<std::string, Names> allowed = {
    {"电网", {"并网有功", "并网无功", "电网频率", "全站 SOC", "今日充电量", "今日放电量"}},
    {"变压器", {"有功", "无功", "负载率"}},
    {"母线", {"电压"}},
    {"电池簇", {"SOC", "有功"}},
    {"断路器", {"状态"}},
    {"隔离开关", {"状态"}},
    {"指示灯", {"状态"}},
    {"PCS", {"数值"}},
    {"光伏阵列", {"数值"}},
    {"风机", {"数值"}},
    {"负荷", {"数值"}},
    {"电表", {"数值"}},
    {"接地", {"数值"}},
    {"熔断器", {"数值"}},
    {"互感器", {"数值"}},
    {"避雷器", {"数值"}},
    {"数值", {"数值"}},
    {"文本", {}},
    {"矩形", {}},
    {"圆形", {}}};
const Names tones = {"warn", "accent", "ok", "subtle", "ink", "danger"};

std::string string_field(const Json& obj, const char* key) {
    return obj.contains(key) && obj.at(key).is_string() ? obj.at(key).get<std::string>() : "";
}

std::string trim(const std::string& s) {
    const char* spaces = " \t\n\r\f\v";
    auto start = s.find_first_not_of(spaces);
    if (start == std::string::npos) return {};

    return s.substr(start, s.find_last_not_of(spaces) - start + 1);
}

bool plain(const std::string& s) {
    if (std::count_if(s.begin(), s.end(), [](unsigned char c) { return (c & 0xc0) != 0x80; }) > 48)
        return false;

    std::string lower = s;
    for (auto& c : lower) {
        if (static_cast<unsigned char>(c) < 32 || c == '<' || c == '>') return false;
        if (c >= 'A' && c <= 'Z') c += 32;
    }

    for (auto value : {"://", "javascript:", "data:", "mailto:", "vbscript:"})
        if (lower.find(value) != std::string::npos) return false;

    return true;
}

bool local_id(const std::string& id) {
    return !id.empty() && id.size() <= 64 &&
           id.find_first_not_of(
               "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") ==
               std::string::npos;
}

bool number(Json& obj, const char* key) {
    if (!obj.contains(key) || !obj.at(key).is_number()) return false;

    double v = obj.at(key).get<double>();
    if (!std::isfinite(v)) return false;
    if (std::abs(v) <= 1216 && v == std::trunc(v)) obj[key] = static_cast<int>(v);
    return true;
}

void check_node(const Json& n, const std::string& path, const std::string& id,
                WiringCheck& result) {
    const auto kind = allowed.find(string_field(n, "kind"));
    if (kind == allowed.end()) result.issue("wiring_kind", path + "/kind", id);

    for (auto key : {"name", "label"}) {
        auto s = string_field(n, key);
        if (!n.contains(key) || !n.at(key).is_string() || !plain(s) ||
            (key == std::string("name") && trim(s).empty()))
            result.issue("wiring_text", path + "/" + key, id);
    }

    if (n.contains("group") && !local_id(string_field(n, "group")))
        result.issue("wiring_id", path + "/group", id);

    if (n.contains("invert") && !n.at("invert").is_boolean())
        result.issue("wiring_flag", path + "/invert", id);

    for (auto key : {"closedColor", "openColor"})
        if (n.contains(key) && !tones.count(string_field(n, key)))
            result.issue("wiring_color", path + "/" + key, id);

    if (!n.contains("bindings") || !n.at("bindings").is_object()) {
        result.issue("wiring_bindings", path + "/bindings", id);
        return;
    }

    for (const auto& [key, b] : n.at("bindings").items()) {
        ++result.bindings;

        if (kind == allowed.end() || !kind->second.count(key) || !b.is_object()) {
            result.issue("wiring_binding_field", path + "/bindings", id);
            continue;
        }

        fields(b, {"device", "type", "point"});
        auto prefix = path + "/bindings/" + key + "/";
        if (string_field(b, "type") != (key == "状态" ? "yx" : "yc"))
            result.issue("wiring_binding_type", prefix + "type", id);

        for (auto k : {"device", "point"}) {
            auto v = string_field(b, k);
            if (v.empty() || v.size() > 64 || v.find('\0') != std::string::npos)
                result.issue("wiring_binding_id", prefix + k, id);
        }
    }
}
}  // namespace

WiringCheck check_document(Json& doc) {
    fields(doc, {"id", "name", "nodes", "wires"});
    WiringCheck check;
    if (!drawing_id_valid(string_field(doc, "id"))) check.issue("wiring_id", "/id");
    auto name = trim(string_field(doc, "name"));
    if (name.empty() || !plain(name))
        check.issue("wiring_text", "/name");
    else
        doc["name"] = name;

    if (!doc.contains("nodes") || !doc.at("nodes").is_array() || doc.at("nodes").empty() ||
        doc.at("nodes").size() > 1000)
        check.issue("wiring_nodes", "/nodes");

    if (!doc.contains("wires") || !doc.at("wires").is_array() || doc.at("wires").size() > 2000)
        check.issue("wiring_wires", "/wires");

    if (!check.valid) return check;

    Names ids;
    std::map<std::string, const Json*> nodes;
    std::set<std::pair<std::string, std::string>> edges;
    for (auto list : {"nodes", "wires"}) {
        const bool node = std::string(list) == "nodes";
        int index = 0;
        for (auto& item : doc.at(list)) {
            auto path = std::string("/") + list + "/" + std::to_string(index++);
            if (!item.is_object()) {
                check.issue("wiring_object", path);
                continue;
            }

            auto id = string_field(item, "id");
            if (!local_id(id) || !ids.insert(id).second) check.issue("wiring_id", path + "/id", id);

            if (!tones.count(string_field(item, "tone")))
                check.issue("wiring_color", path + "/tone", id);

            if (item.contains("horizontal") && !item.at("horizontal").is_boolean())
                check.issue("wiring_flag", path + "/horizontal", id);

            if (node) {
                fields(item, {"id", "kind", "name", "label", "x", "y", "w", "h", "tone", "bindings",
                              "group", "horizontal", "invert", "closedColor", "openColor"});
                nodes.emplace(id, &item);

                for (auto [pos, dim, bound] :
                     {std::tuple{"x", "w", 1216}, std::tuple{"y", "h", 824}}) {
                    if (!number(item, dim) || item.at(dim) < 4 || item.at(dim) > bound) {
                        check.issue("wiring_geometry", path + "/" + dim, id);
                        continue;
                    }

                    double half = item.at(dim).get<double>() / 2;
                    if (!number(item, pos) || item.at(pos) < half || item.at(pos) > bound - half)
                        check.issue("wiring_geometry", path + "/" + pos, id);
                }

                check_node(item, path, id, check);

                if (check.bindings > 2000) {
                    check.issue("wiring_binding_limit", path + "/bindings", id);
                    return check;
                }

                continue;
            }

            fields(item, {"id", "from", "to", "tone", "horizontal", "tap", "flow"});
            auto a = string_field(item, "from"), b = string_field(item, "to");
            if (!nodes.count(a)) check.issue("wiring_endpoint", path + "/from", id);

            if (!nodes.count(b) || a == b || !edges.insert(std::minmax(a, b)).second)
                check.issue("wiring_endpoint", path + "/to", id);

            if (item.contains("tap") &&
                (!number(item, "tap") || item.at("tap") < -0.5 || item.at("tap") > 0.5))
                check.issue("wiring_tap", path + "/tap", id);

            if (item.contains("flow")) {
                auto it = nodes.find(string_field(item, "flow"));
                auto kind = it == nodes.end() ? "" : string_field(*it->second, "kind");
                if (kind != "电网" && kind != "变压器" && kind != "电池簇")
                    check.issue("wiring_flow", path + "/flow", id);
                else if (!it->second->contains("bindings") ||
                         !it->second->at("bindings").contains(kind == "电网" ? "并网有功" : "有功"))
                    check.issue("wiring_flow_unbound", path + "/flow", id, true);
            }
        }
    }

    return check;
}

Json read_document(const database::WiringRow& row, WiringCheck& check) {
    try {
        auto doc = parse_wiring(row.document);
        check = check_document(doc);
        if (check.valid && doc.at("id") == row.drawing_id && doc.at("name") == row.name) return doc;
    } catch (const ApiError&) {
    } catch (const Json::exception&) {
    }

    throw ApiError(503, "CorruptData", "wiring_document_corrupt");
}
}  // namespace ems::web
