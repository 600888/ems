/**
 * @file alarm.h
 * @brief 告警定义与告警事件（design.md 第 6.1 节）
 *
 * 策略负责产生和恢复告警，Web 负责人工确认。公共仓储维护持久生命周期。
 */
#pragma once

#include <common/core/identity.h>
#include <common/core/time.h>

#include <string>

namespace ems::model {

using AlarmId = core::StrongId<core::AlarmIdTag>;

/// 告警级别
enum class AlarmSeverity : std::uint8_t { Info = 0, Warning = 1, Critical = 2 };

/// 告警生命周期事件（状态机在策略模块，这里只描述事件事实）
enum class AlarmLifecycle : std::uint8_t {
    Occurred = 0,     ///< 发生
    Cleared = 1,      ///< 恢复
    Acknowledged = 2  ///< 确认
};

/// 告警定义
struct AlarmDefinition {
    std::string alarm_code;  ///< 稳定告警编码
    std::string name;
    AlarmSeverity severity{AlarmSeverity::Warning};
    std::string capability_code;  ///< 关联能力（可选）
    std::string rule_ref;         ///< 规则引用（规则引擎在策略模块）
    bool enabled{true};
};

/// 告警事件
struct AlarmEvent {
    core::EventId event_id;    ///< 持久受理前生成
    AlarmId alarm_id;          ///< 一次发生的稳定 ID，恢复与确认沿用
    std::string alarm_code;    ///< 规则/定义引用
    core::DeviceId device_id;  ///< 告警所属设备树节点
    AlarmLifecycle lifecycle{AlarmLifecycle::Occurred};
    std::string acknowledged_by;  ///< 确认者（lifecycle == Acknowledged 时有效）
    std::string detail;           ///< 脱敏详情
    core::UtcMicros event_time{core::kInvalidUtcMicros};
    core::UtcMicros ingest_time{core::kInvalidUtcMicros};
};

/**
 * @brief 返回告警等级的稳定诊断名称。
 * @param[in] s 待解析的文本。
 * @return 对应对象的指针。
 */
inline const char* to_string(AlarmSeverity s) noexcept {
    switch (s) {
        case AlarmSeverity::Info:
            return "Info";
        case AlarmSeverity::Warning:
            return "Warning";
        case AlarmSeverity::Critical:
            return "Critical";
    }

    return "Unknown";
}

/**
 * @brief 返回告警生命周期状态的稳定诊断名称。
 * @param[in] l 长度或左侧值。
 * @return 对应对象的指针。
 */
inline const char* to_string(AlarmLifecycle l) noexcept {
    switch (l) {
        case AlarmLifecycle::Occurred:
            return "Occurred";
        case AlarmLifecycle::Cleared:
            return "Cleared";
        case AlarmLifecycle::Acknowledged:
            return "Acknowledged";
    }

    return "Unknown";
}

}  // namespace ems::model
