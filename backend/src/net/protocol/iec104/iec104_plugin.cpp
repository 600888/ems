#include <array>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "net/protocol/iec104_protocol.h"
#include "net/protocol/protocol_plugin_api.h"
#include "net/protocol/protocol_types.h"

using ems::net::enum_value;
using ems::net::protocol::ConnectionState;
using ems::net::protocol::OperationResult;
using ems::net::protocol::PluginLimits;

namespace {
using ems::net::protocol::Iec104Protocol;

const EmPluginInfo kInfo = {EMS_PLUGIN_API_VERSION, "IEC104",
                            "IEC104 PIMPL event client and read-only server", "1.0.0"};

struct Instance {
    Iec104Protocol protocol;
    std::mutex mutex;
    std::array<char, enum_value(PluginLimits::ErrorBytes)> error{};
    std::string pending;
    std::vector<std::string> pending_codes;
    int pending_count{0};
    std::string pending_controls;
    int pending_control_count{0};

    void set_error(const char* text) noexcept {
        std::snprintf(error.data(), error.size(), "%s", text ? text : "Unknown plugin error");
    }
};

template <typename Operation>
int invoke(void* opaque, Operation operation) noexcept {
    if (!opaque) return enum_value(OperationResult::Failure);

    auto* instance = static_cast<Instance*>(opaque);
    try {
        std::lock_guard<std::mutex> lock(instance->mutex);
        instance->error[0] = '\0';
        const int result = operation(*instance);
        if (result < 0 && !instance->error[0])
            instance->set_error(instance->protocol.last_error().c_str());

        return result;
    } catch (const std::exception& error) {
        instance->set_error(error.what());
    } catch (...) {
        instance->set_error("Unknown exception at plugin boundary");
    }

    return enum_value(OperationResult::Failure);
}
}  // namespace

extern "C" {

EMS_PLUGIN_EXPORT const EmPluginInfo* EMS_PLUGIN_CALL ems_plugin_info(void) { return &kInfo; }

EMS_PLUGIN_EXPORT int EMS_PLUGIN_CALL
ems_plugin_set_traffic_handler(void* opaque, ems_plugin_traffic_callback callback, void* user) {
    if (!opaque) return -1;
    try {
        static_cast<Instance*>(opaque)->protocol.set_traffic_handler(callback, user);
        return 0;
    } catch (...) {
        return -1;
    }
}

EMS_PLUGIN_EXPORT void* EMS_PLUGIN_CALL ems_plugin_create(void) {
    try {
        return new Instance();
    } catch (...) {
        return nullptr;
    }
}

EMS_PLUGIN_EXPORT void EMS_PLUGIN_CALL ems_plugin_destroy(void* opaque) {
    try {
        delete static_cast<Instance*>(opaque);
    } catch (...) {
    }
}

EMS_PLUGIN_EXPORT int EMS_PLUGIN_CALL ems_plugin_init(void* opaque, const char* config) {
    return invoke(opaque, [&](Instance& instance) {
        if (!config) {
            instance.set_error("Config is null");
            return enum_value(OperationResult::Failure);
        }

        instance.pending.clear();
        instance.pending_controls.clear();
        return instance.protocol.initialize(config);
    });
}

EMS_PLUGIN_EXPORT int EMS_PLUGIN_CALL ems_plugin_connect(void* opaque) {
    return invoke(opaque, [](Instance& instance) { return instance.protocol.connect(); });
}

EMS_PLUGIN_EXPORT int EMS_PLUGIN_CALL ems_plugin_disconnect(void* opaque) {
    return invoke(opaque, [](Instance& instance) {
        instance.pending.clear();
        instance.pending_controls.clear();
        return instance.protocol.disconnect();
    });
}

EMS_PLUGIN_EXPORT int EMS_PLUGIN_CALL ems_plugin_read_batch(void* opaque, const char* const codes[],
                                                            int count, char* output, int capacity) {
    if (output && capacity > 0) output[0] = '\0';
    return invoke(opaque, [&](Instance& instance) {
        if (count < 0 || count > enum_value(PluginLimits::MaxBatchPoints) || (!codes && count) ||
            !output || capacity <= 0) {
            instance.set_error("Invalid batch arguments");
            return enum_value(OperationResult::Failure);
        }

        std::vector<std::string> points;
        points.reserve(static_cast<std::size_t>(count));

        for (int i = 0; i < count; ++i) {
            if (!codes[i]) {
                instance.set_error("Point code is null");
                return enum_value(OperationResult::Failure);
            }

            points.emplace_back(codes[i]);
        }

        if (instance.pending.empty() || instance.pending_codes != points) {
            instance.pending.clear();
            instance.pending_count = instance.protocol.read_batch(points, instance.pending);
            if (instance.pending_count < 0) return enum_value(OperationResult::Failure);

            instance.pending_codes = points;
        }

        if (instance.pending.size() + 1 > static_cast<std::size_t>(capacity)) {
            std::snprintf(instance.error.data(), instance.error.size(),
                          "Result buffer too small; required=%zu", instance.pending.size() + 1);
            return enum_value(OperationResult::BufferTooSmall);
        }

        std::memcpy(output, instance.pending.c_str(), instance.pending.size() + 1);
        instance.pending.clear();
        return instance.pending_count;
    });
}

EMS_PLUGIN_EXPORT int EMS_PLUGIN_CALL ems_plugin_write(void* opaque, const char* code,
                                                       double value) {
    return invoke(opaque, [&](Instance& instance) {
        if (!code) {
            instance.set_error("Point code is null");
            return enum_value(OperationResult::Failure);
        }

        instance.pending.clear();
        return instance.protocol.write(code, value);
    });
}

EMS_PLUGIN_EXPORT int EMS_PLUGIN_CALL ems_plugin_write_until(void* opaque, const char* code,
                                                             double value, int64_t expires_at_ms) {
    return invoke(opaque, [&](Instance& instance) {
        if (!code) {
            instance.set_error("Point code is null");
            return enum_value(OperationResult::Failure);
        }

        instance.pending.clear();
        return instance.protocol.write_until(code, value, expires_at_ms);
    });
}

EMS_PLUGIN_EXPORT int EMS_PLUGIN_CALL ems_plugin_take_controls(void* opaque, char* output,
                                                               int capacity) {
    if (output && capacity > 0) output[0] = '\0';
    return invoke(opaque, [&](Instance& instance) {
        if (!output || capacity <= 0) {
            instance.set_error("Invalid control buffer");
            return enum_value(OperationResult::Failure);
        }

        if (instance.pending_controls.empty()) {
            const int count = instance.protocol.take_controls(instance.pending_controls);
            if (count < 0) return enum_value(OperationResult::Failure);

            instance.pending_control_count = count;

            if (count == 0) {
                instance.pending_controls.clear();
                return 0;
            }
        }

        if (instance.pending_controls.size() + 1 > static_cast<std::size_t>(capacity)) {
            std::snprintf(instance.error.data(), instance.error.size(),
                          "Control buffer too small; required=%zu",
                          instance.pending_controls.size() + 1);
            return enum_value(OperationResult::BufferTooSmall);
        }

        std::memcpy(output, instance.pending_controls.c_str(),
                    instance.pending_controls.size() + 1);
        // 交付后清空缓存，避免同一批请求重复投递。
        instance.pending_controls.clear();
        return instance.pending_control_count;
    });
}

EMS_PLUGIN_EXPORT int EMS_PLUGIN_CALL ems_plugin_resolve_control(void* opaque, int64_t control_id,
                                                                 int accepted, const char* reason) {
    return invoke(opaque, [&](Instance& instance) {
        return instance.protocol.resolve_control(control_id, accepted != 0, reason ? reason : "");
    });
}

EMS_PLUGIN_EXPORT int EMS_PLUGIN_CALL ems_plugin_is_connected(void* opaque) {
    return invoke(opaque, [](Instance& instance) {
        return instance.protocol.is_connected() ? enum_value(ConnectionState::Connected)
                                                : enum_value(ConnectionState::Disconnected);
    });
}

EMS_PLUGIN_EXPORT const char* EMS_PLUGIN_CALL ems_plugin_last_error(void* opaque) {
    if (!opaque) return "No instance";

    auto* instance = static_cast<Instance*>(opaque);
    try {
        std::lock_guard<std::mutex> lock(instance->mutex);
        if (!instance->error[0]) instance->set_error(instance->protocol.last_error().c_str());
        return instance->error.data();
    } catch (...) {
        return "Cannot obtain plugin error";
    }
}

}  // extern "C"
