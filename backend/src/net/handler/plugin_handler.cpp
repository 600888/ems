#include "net/handler/plugin_handler.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>
#include <stdexcept>

#include "net/protocol/plugin_manager.h"
#include "net/protocol/protocol_types.h"
#include "net/traffic_log.h"

namespace ems::net::handler {
using protocol::ConnectionState;
using protocol::OperationResult;
using protocol::PluginLimits;
using protocol::SampleQuality;

namespace {
std::uint64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

json normalized_config(json config, const std::string& protocol) {
    if (!config.is_object()) throw std::invalid_argument("Config must be a JSON object");

    if (config.contains("settings")) {
        auto settings = config.at("settings");
        if (settings.is_string())
            settings = settings.get<std::string>().empty()
                           ? json::object()
                           : json::parse(settings.get<std::string>());

        if (!settings.is_object()) throw std::invalid_argument("settings must be a JSON object");

        for (auto it = settings.begin(); it != settings.end(); ++it)
            if (!config.contains(it.key())) config[it.key()] = it.value();
    }

    if (config.contains("protocol") && config.at("protocol") != protocol)
        throw std::invalid_argument("Config protocol does not match handler");

    config["protocol"] = protocol;
    const auto role = config.value("local_role", config.value("role", std::string("client")));
    if (role != "client" && role != "server" && role != "server_readonly")
        throw std::invalid_argument("Invalid handler role");

    config["local_role"] = role == "client" ? "client" : "server";
    config["role"] = role == "client" ? "client" : "server_readonly";

    if (protocol == "ModbusTCP" || protocol == "ModbusRTU") {
        const std::string transport = protocol == "ModbusTCP" ? "tcp" : "rtu";
        if (config.contains("transport") && config.at("transport") != transport)
            throw std::invalid_argument("Modbus transport does not match handler");

        config["transport"] = transport;
    }

    return config;
}
}  // namespace

class PluginHandler::Impl {
   public:
    collect::PluginManager& manager;
    const std::string protocol;
    mutable std::mutex mutex;
    void* instance{nullptr};
    collect::PluginManager::PluginFunctions functions;
    std::string error;
    std::unique_ptr<ChannelTrafficLog> traffic_context;

    Impl(collect::PluginManager& owner, std::string name)
        : manager(owner), protocol(std::move(name)) {
        if (protocol.empty()) throw std::invalid_argument("Protocol name is empty");
    }

    ~Impl() {
        // 释放失败由管理器继续持有资源，不能提前卸载可能还有回调的库。
        if (instance) {
            if (functions.set_traffic_handler_fn)
                functions.set_traffic_handler_fn(instance, nullptr, nullptr);

            manager.release(instance);
        }
    }

    void plugin_error() {
        const char* text = functions.last_error_fn(instance);
        error = text ? text : "Unknown plugin error";
    }
};

PluginHandler::PluginHandler(collect::PluginManager& manager, const std::string& protocol_name)
    : impl_(std::make_unique<Impl>(manager, protocol_name)) {}

PluginHandler::~PluginHandler() = default;

bool PluginHandler::initialize(const json& config) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    try {
        if (impl_->instance && impl_->functions.is_connected_fn(impl_->instance) ==
                                   enum_value(ConnectionState::Connected))
            throw std::invalid_argument("Disconnect before reconfiguring handler");

        const auto text = normalized_config(config, impl_->protocol).dump();
        auto channel = config.value("name", std::string{});
        if (channel.empty()) channel = config.value("channel_id", json(0)).dump();
        auto traffic = std::make_unique<ChannelTrafficLog>(channel, impl_->protocol);

        // 新配置使用临时实例验证；失败不破坏之前已校验的配置。
        auto release = [&](void* instance) {
            const auto functions = impl_->manager.get_instance_functions(instance);
            if (functions.set_traffic_handler_fn)
                functions.set_traffic_handler_fn(instance, nullptr, nullptr);

            impl_->manager.release(instance);
        };

        std::unique_ptr<void, decltype(release)> candidate(impl_->manager.load(impl_->protocol),
                                                           release);
        if (!candidate) throw std::runtime_error(impl_->manager.last_error());

        const auto functions = impl_->manager.get_instance_functions(candidate.get());
        if (functions.init_fn(candidate.get(), text.c_str()) !=
            enum_value(OperationResult::Success)) {
            const char* error = functions.last_error_fn(candidate.get());
            throw std::runtime_error(error ? error : "Plugin initialization failed");
        }

        if (functions.set_traffic_handler_fn &&
            functions.set_traffic_handler_fn(candidate.get(), ChannelTrafficLog::callback,
                                             traffic.get()) != 0)
            throw std::runtime_error("Cannot attach channel traffic observer");

        if (impl_->instance) {
            if (impl_->functions.set_traffic_handler_fn)
                impl_->functions.set_traffic_handler_fn(impl_->instance, nullptr, nullptr);

            if (!impl_->manager.release(impl_->instance)) {
                if (impl_->functions.set_traffic_handler_fn && impl_->traffic_context)
                    impl_->functions.set_traffic_handler_fn(
                        impl_->instance, ChannelTrafficLog::callback, impl_->traffic_context.get());

                throw std::runtime_error(impl_->manager.last_error());
            }
        }

        impl_->instance = candidate.release();
        impl_->functions = functions;
        impl_->traffic_context = std::move(traffic);
        impl_->error.clear();
        return true;
    } catch (const std::exception& error) {
        impl_->error = error.what();
        return false;
    }
}

bool PluginHandler::connect() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->instance) {
        impl_->error = "Initialize handler before connecting";
        return false;
    }

    if (impl_->functions.connect_fn(impl_->instance) != enum_value(OperationResult::Success)) {
        impl_->plugin_error();
        return false;
    }

    impl_->error.clear();
    return true;
}

bool PluginHandler::disconnect() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->instance &&
        impl_->functions.disconnect_fn(impl_->instance) != enum_value(OperationResult::Success)) {
        impl_->plugin_error();
        return false;
    }

    impl_->error.clear();
    return true;
}

bool PluginHandler::is_connected() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->instance && impl_->functions.is_connected_fn(impl_->instance) ==
                                  enum_value(ConnectionState::Connected);
}

int PluginHandler::read_batch(const std::vector<std::string>& codes,
                              std::vector<PointValue>& results) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    results.clear();

    try {
        if (!impl_->instance) throw std::runtime_error("Handler has not been initialized");
        if (codes.size() > enum_value(PluginLimits::MaxBatchPoints))
            throw std::invalid_argument("Batch too large");

        std::vector<const char*> pointers;
        pointers.reserve(codes.size());
        for (const auto& code : codes) pointers.push_back(code.c_str());
        std::vector<char> output(enum_value(PluginLimits::InitialResultBytes));
        constexpr std::size_t max_bytes = enum_value(PluginLimits::MaxResultBytes);
        int count;
        do {
            count = impl_->functions.read_batch_fn(impl_->instance, pointers.data(),
                                                   static_cast<int>(pointers.size()), output.data(),
                                                   static_cast<int>(output.size()));
            if (count != enum_value(OperationResult::BufferTooSmall) || output.size() == max_bytes)
                break;

            output.resize(
                std::min(output.size() * enum_value(PluginLimits::BufferGrowthFactor), max_bytes));
        } while (true);

        if (count < 0) {
            impl_->plugin_error();
            return enum_value(OperationResult::Failure);
        }

        const auto terminator = std::find(output.begin(), output.end(), '\0');
        if (terminator == output.end())
            throw std::runtime_error("Plugin result is not NUL terminated");

        const auto samples = json::parse(output.begin(), terminator);
        if (!samples.is_array() || samples.size() != codes.size())
            throw std::runtime_error("Plugin result size does not match batch");

        int valid = 0;
        std::vector<PointValue> parsed;
        parsed.reserve(codes.size());

        for (std::size_t i = 0; i < samples.size(); ++i) {
            const auto& item = samples[i];
            if (!item.is_object() || item.value("code", std::string()) != codes[i])
                throw std::runtime_error("Plugin result order does not match batch");

            PointValue point;
            point.code = codes[i];
            point.quality = item.value("quality", enum_value(SampleQuality::Invalid));
            const auto value = item.find("value");
            if (value != item.end() && value->is_number())
                point.value = value->get<double>();
            else if (value != item.end() && value->is_boolean())
                point.value = value->get<bool>() ? 1 : 0;
            else if (point.quality == enum_value(SampleQuality::Good))
                point.quality = enum_value(SampleQuality::Error);

            if (!std::isfinite(point.value)) {
                point.value = 0;
                point.quality = enum_value(SampleQuality::Error);
            }

            if (point.quality < 0) point.quality = enum_value(SampleQuality::Invalid);
            point.timestamp = item.value("timestamp", now_ms());
            point.rawValue = item.value("rawValue", std::int64_t{0});
            point.details = item;
            if (point.quality == enum_value(SampleQuality::Good)) ++valid;
            parsed.push_back(std::move(point));
        }

        if (valid != count) throw std::runtime_error("Plugin result count does not match quality");

        results = std::move(parsed);
        impl_->error.clear();
        return valid;
    } catch (const std::exception& error) {
        impl_->error = error.what();
        return enum_value(OperationResult::Failure);
    }
}

bool PluginHandler::write_value(const std::string& code, double value) {
    return write_value_until(code, value, static_cast<std::int64_t>(now_ms()) + 3000);
}

bool PluginHandler::write_value_until(const std::string& code, double value,
                                      std::int64_t expires_at_ms) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->instance) {
        impl_->error = "Handler has not been initialized";
        return false;
    }

    const int result =
        impl_->functions.write_until_fn
            ? impl_->functions.write_until_fn(impl_->instance, code.c_str(), value, expires_at_ms)
            : impl_->functions.write_fn(impl_->instance, code.c_str(), value);
    if (result != enum_value(OperationResult::Success)) {
        impl_->plugin_error();
        return false;
    }

    impl_->error.clear();
    return true;
}

int PluginHandler::peer_controls(std::string& result_json) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    result_json.clear();
    if (!impl_->instance || !impl_->functions.take_controls_fn) return -1;

    std::vector<char> output(enum_value(PluginLimits::InitialResultBytes));
    constexpr std::size_t max_bytes = 1024 * 1024;  // 一条控制请求约 200 字节，1 MiB 足够
    int count;
    do {
        count = impl_->functions.take_controls_fn(impl_->instance, output.data(),
                                                  static_cast<int>(output.size()));
        if (count != enum_value(OperationResult::BufferTooSmall) || output.size() >= max_bytes)
            break;

        output.resize(
            std::min(output.size() * enum_value(PluginLimits::BufferGrowthFactor), max_bytes));
    } while (true);

    if (count < 0) {
        impl_->plugin_error();
        return enum_value(OperationResult::Failure);
    }

    const auto terminator = std::find(output.begin(), output.end(), '\0');
    result_json.assign(output.begin(), terminator);
    impl_->error.clear();
    return count;
}

bool PluginHandler::resolve_peer_control(std::int64_t control_id, bool accepted,
                                         const std::string& reason) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->instance || !impl_->functions.resolve_control_fn) {
        impl_->error = "Plugin does not support northbound control results";
        return false;
    }

    if (impl_->functions.resolve_control_fn(impl_->instance, control_id, accepted ? 1 : 0,
                                            reason.c_str()) !=
        enum_value(OperationResult::Success)) {
        impl_->plugin_error();
        return false;
    }

    impl_->error.clear();
    return true;
}

std::string PluginHandler::last_error() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->error;
}

std::string PluginHandler::protocol_name() const { return impl_->protocol; }
}  // namespace ems::net::handler
