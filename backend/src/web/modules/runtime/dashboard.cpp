#include "dashboard.h"

#include <common/database/configuration/i_device_config_repository.h>
#include <rtdb/model/configuration_catalog.h>

#include <cmath>

namespace ems::web {
namespace {
struct Metric {
    std::string code;
    std::string name;
    std::string unit;
};

// 自动发现只接受明确的汇总语义，不叠加可能互相覆盖的 PCS、支路和总表。
const std::map<std::string, Metric> metrics{
    {"pv", {"pv_power", "光伏功率", "MW"}},
    {"grid", {"grid_power", "电网功率", "MW"}},
    {"storage", {"storage_power", "储能功率", "MW"}},
    {"load", {"load_power", "负载功率", "MW"}},
    {"voltage", {"bus_voltage", "母线电压", "kV"}},
    {"frequency", {"grid_frequency", "电网频率", "Hz"}},
    {"installed", {"pv_capacity", "光伏装机容量", "MW"}},
    {"peak", {"load_peak", "今日负载峰值", "MW"}},
    {"soc", {"soc", "全站 SOC", "%"}},
    {"soh", {"soh", "电池健康度", "%"}},
    {"availableCharge", {"charge_available", "可充电量", "MWh"}},
    {"availableDischarge", {"discharge_available", "可放电量", "MWh"}},
    {"generation", {"pv_energy_today", "光伏发电量", "MWh"}},
    {"consumption", {"load_energy_today", "负载用电量", "MWh"}},
    {"charge", {"charge_today", "今日充电量", "MWh"}},
    {"discharge", {"discharge_today", "今日放电量", "MWh"}},
    {"purchase", {"import_today", "今日购电量", "MWh"}},
    {"feed", {"export_today", "今日上网量", "MWh"}},
};

double factor(const std::string& unit, const std::string& target) {
    if (unit == target) return 1;
    if (target == "kV" && unit == "V") return 0.001;

    if (target == "MW" || target == "MWh") {
        if (unit == "k" + target.substr(1)) return 0.001;
        if (unit == target.substr(1)) return 0.000001;
    }

    return 0;
}

std::string normalized(std::string name) {
    for (auto& c : name)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';

    return name;
}
}  // namespace

MonitorCatalog::MonitorCatalog(const database::DeviceConfigRecords& records)
    : runtime(take(rtdb::configuration_catalog(records))) {
    std::map<std::string, std::string> names;
    for (const auto& [key, metric] : metrics) {
        names.emplace(metric.code, key);
        names.emplace(normalized(metric.name), key);
    }

    names.emplace("并网有功", "grid");

    for (const auto& point : records.points_yc) {
        for (const auto& name : {point.semantic_code, point.code, point.name}) {
            if (name.empty()) continue;

            auto match = names.find(normalized(name));
            if (match == names.end()) continue;

            auto& candidate = automatic[match->second];
            if (!candidate.point_id.empty() && candidate.point_id != point.point_id)
                candidate.ambiguous = true;

            candidate.point_id = point.point_id;
            // 主接线图约定送出为正，首页和策略约定购电为正。
            if (name == "并网有功") candidate.reverse = true;
        }
    }
}

Json dashboard_metrics(const MonitorCatalog& catalog, const Json& bindings,
                       const std::function<Json(const rtdb::RuntimePoint&)>& sample) {
    if (!bindings.is_object()) throw ApiError(400, "InvalidArgument", "object_required");

    for (const auto& [key, binding] : bindings.items()) {
        if (!metrics.count(key)) throw ApiError(400, "InvalidArgument", "unknown_field");

        fields(binding, {"device", "point", "reverse"});
        text(binding, "device");
        text(binding, "point");
        const bool power = key == "grid" || key == "pv" || key == "storage" || key == "load";
        if (binding.contains("reverse") &&
            (!binding.at("reverse").is_boolean() || (!power && binding.at("reverse") == true)))
            throw ApiError(400, "InvalidArgument", "dashboard_reverse_invalid");
    }

    Json result = Json::object();
    std::map<std::string, Json> samples;
    for (const auto& [key, metric] : metrics) {
        auto& item = result[key];
        item = {{"value", nullptr}, {"unit", metric.unit}, {"quality", "unbound"}};
        std::string id, owner;
        bool reverse = false;
        if (bindings.contains(key)) {
            const auto& binding = bindings.at(key);
            id = binding.at("point").get<std::string>();
            owner = binding.at("device").get<std::string>();
            reverse = binding.value("reverse", false);
        } else {
            auto it = catalog.automatic.find(key);
            if (it == catalog.automatic.end()) continue;

            if (it->second.ambiguous) {
                item["quality"] = "ambiguous";
                continue;
            }

            id = it->second.point_id;
            reverse = it->second.reverse;
        }

        const auto* point = catalog.runtime->findPoint(core::PointId{id});
        if (!point || point->point_type != model::PointType::YC ||
            (!owner.empty() && owner != point->device_id.value())) {
            item["quality"] = "unresolved";
            continue;
        }

        const double scale = factor(point->unit, metric.unit) * (reverse ? -1 : 1);
        if (scale == 0) {
            item["quality"] = "unit_mismatch";
            continue;
        }

        if (!point->enabled) {
            item["quality"] = "disabled";
            continue;
        }

        item["source"] = {{"device", point->device_id.value()}, {"point", id}, {"scale", scale}};
        auto [it, inserted] = samples.try_emplace(id);
        if (inserted) it->second = sample(*point);
        const auto& row = it->second;
        item["quality"] = row.at("quality");
        const auto& data = row.at("sample");
        if (data.is_null()) continue;

        item["timestamp"] = data.at("timestamp");
        if (row.at("quality") != "good") continue;

        const auto& raw = data.at("value");
        if (!raw.is_number()) {
            item["quality"] = "invalid";
            continue;
        }

        const auto value = raw.get<double>() * scale;
        if (!std::isfinite(value) || (metric.unit == "%" && (value < 0 || value > 100))) {
            item["quality"] = "invalid";
            continue;
        }

        item["value"] = value;
    }

    return result;
}
}  // namespace ems::web
