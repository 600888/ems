#pragma once
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "spdlog/async.h"
#include "spdlog/spdlog.h"
// #include "spdlog/sinks/basic_file_sink.h"
#include <nlohmann/json.hpp>

#include "spdlog/sinks/rotating_file_sink.h"
#include "spdlog/sinks/stdout_color_sinks.h"
#include "util/conf.hpp"

// 编译release、链接时优化选项增加速度：-Wall -pthread -O3 -flto -DNDEBUG

#ifdef DEBUG
// 在spdlog.h之前定义才有效
#ifndef SPDLOG_TRACE_ON
#define SPDLOG_TRACE_ON
#endif

#ifndef SPDLOG_DEBUG_ON
#define SPDLOG_DEBUG_ON
#endif

#endif

// Linux使用CLOCK_REALTIME_COARSE
#ifndef SPDLOG_CLOCK_COARSE
#define SPDLOG_CLOCK_COARSE
#endif

using LV = spdlog::level::level_enum;

/**
 * @brief 将 UTF-8 日志路径转换为 spdlog 使用的原生文件名。
 * @param[in] path UTF-8 日志文件路径。
 * @return Windows 宽字符文件名或其他平台的 UTF-8 文件名。
 * @throws std::filesystem::filesystem_error 路径编码转换失败。
 */
inline spdlog::filename_t logFilename(const std::string& path) {
#if defined(_WIN32) && defined(SPDLOG_WCHAR_FILENAMES)
    return std::filesystem::u8path(path).native();
#else
    return path;
#endif
}

struct LogInfo {
    LV level = LV::debug;
    long long fileSize = 10;
    int count = 10;
};

/** @brief 按配置初始化默认异步日志器。 */
class LogInitializer {
   public:
    /**
     * @brief 仅在首次构造时初始化指定日志器。
     * @param[in] defaultLoggerName 默认日志器名称。
     * @param[in] defalutLogLevel 默认日志级别。
     * @param[in] enableTerminalLog 是否同时输出到终端。
     * @param[in] threadNum 工作线程数量。
     */
    LogInitializer(const std::string& defaultLoggerName, LV defalutLogLevel = LV::debug,
                   bool enableTerminalLog = false, const int threadNum = 1) noexcept {
        static std::once_flag flag = std::once_flag();
        std::call_once(flag, init, defaultLoggerName, defalutLogLevel, enableTerminalLog,
                       threadNum);
    }

   private:
    /**
     * @brief 禁止复制日志初始化器。
     * @param[in] other 待复制或移动的源对象。
     */
    LogInitializer(const LogInitializer& other) = delete;

    /**
     * @brief 禁止复制赋值日志初始化器。
     * @param[in] other 待复制或移动的源对象。
     */
    LogInitializer& operator=(const LogInitializer& other) = delete;

    /**
     * @brief 从配置文件读取各模块日志等级和滚动参数。
     * @param[in] defaultLogLevel 配置未指定等级时使用的默认值。
     * @return 匹配条件的数据集合。
     */
    static inline std::unordered_map<std::string, LogInfo> _readLogConf(LV defaultLogLevel) {
        std::unordered_map<std::string, LogInfo> logConfMap;
        std::unordered_map<std::string, LV> logLevelMap{
            {"debug", LV::debug}, {"info", LV::info},         {"trace", LV::trace},
            {"error", LV::err},   {"critical", LV::critical}, {"warn", LV::warn},
            {"off", LV::off}};

        try {
            std::ifstream in(logConfPath(), std::ios::in);
            if (!in.is_open()) {
                std::cerr << "无法打开日志配置文件: " << logConfPath() << std::endl;
                return logConfMap;
            }

            std::string jsonContent((std::istreambuf_iterator<char>(in)),
                                    std::istreambuf_iterator<char>());
            in.close();

            nlohmann::json jsonDoc = nlohmann::json::parse(jsonContent);

            // 遍历所有模块并打印其级别和文件大小
            if (jsonDoc.contains("modules") && jsonDoc["modules"].is_object()) {
                for (auto it = jsonDoc["modules"].begin(); it != jsonDoc["modules"].end(); ++it) {
                    LogInfo logInfo;
                    logInfo.level = defaultLogLevel;
                    std::string modulesStr = it.key();
                    auto& mod = it.value();
                    if (mod.contains("level") && mod["level"].is_string()) {
                        std::string levelStr = mod["level"].get<std::string>();
                        if (auto isFind = logLevelMap.find(levelStr) != logLevelMap.end()) {
                            logInfo.level = logLevelMap[levelStr];
                        }
                    }

                    if (mod.contains("file_size") && mod["file_size"].is_number_integer()) {
                        auto fileSize = mod["file_size"].get<int>();
                        if (fileSize > 0) logInfo.fileSize = fileSize;
                    }

                    if (mod.contains("count") && mod["count"].is_number_integer()) {
                        auto count = mod["count"].get<int>();
                        if (count > 0) logInfo.count = count;
                    }

                    logConfMap[modulesStr] = logInfo;
                }
            }
        } catch (...) {
        }

        return logConfMap;
    }

    /**
     * @brief 建立日志 sink、异步线程池和默认日志器。
     * @param[in] defaultLoggerName 默认日志器名称。
     * @param[in] defalutLogLevel 默认日志级别。
     * @param[in] enableTerminalLog 是否同时输出到终端。
     * @param[in] threadNum 工作线程数量。
     */
    static inline void init(const std::string& defaultLoggerName, LV defalutLogLevel,
                            bool enableTerminalLog, const int threadNum) noexcept {
        try {
            if (defaultLoggerName.empty() || spdlog::get(defaultLoggerName) != nullptr) {
                return;
            }

            // 读取配置文件
            std::unordered_map<std::string, LogInfo> logConfMap = _readLogConf(defalutLogLevel);
            constexpr int oneMb = 1024 * 1024;
            long long fileSize = 10 * oneMb;
            LV logLevel = defalutLogLevel;
            int count = 10;
            if (auto it = logConfMap.find(defaultLoggerName) != logConfMap.end()) {
                logLevel = logConfMap[defaultLoggerName].level;
                fileSize = logConfMap[defaultLoggerName].fileSize * oneMb;
                count = logConfMap[defaultLoggerName].count;
            }

            // 添加目的端
            std::vector<spdlog::sink_ptr> sinks;

            // 检查是否开启控制台
            if (enableTerminalLog) {
                sinks.push_back(std::make_shared<spdlog::sinks::stdout_color_sink_mt>());
            }

            // 日志路径
            std::string logDir = logPath() + defaultLoggerName;
            std::filesystem::create_directories(std::filesystem::u8path(logDir));

            std::string logFilePath = logDir + "/" + defaultLoggerName;
            if (logLevel == LV::debug) {
                logFilePath += "-debug.log";
            } else {
                logFilePath += ".log";
            }

            // 设置为滚动模式
            // 当程序重启时，如果希望将之前的日志文件立即归档为备份文件，并开始写入新的日志文件，而不是继续写入之前的文件直到达到最大大小才旋转，就可以将 rotate_on_open 设置为 true 。
            auto rotating_sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
                logFilename(logFilePath), fileSize, count, false);
            sinks.push_back(rotating_sink);

            // 设置为异步模式
            spdlog::init_thread_pool(
                8192, threadNum);  // 不要在其他地方再次调用init_thread_pool，否则会导致线程池析构
            std::shared_ptr<spdlog::logger> defaultLogger = std::make_shared<spdlog::async_logger>(
                defaultLoggerName, begin(sinks), end(sinks), spdlog::thread_pool(),
                spdlog::async_overflow_policy::block);

            // register日志
            spdlog::register_logger(defaultLogger);

            // 设置日志等级
            defaultLogger->set_level(logLevel);

            // 设置日志格式[年-月-日 时:分:秒.毫秒][进程号:线程号][调试级别](宏定义中添加: [文件名:行号]<函数名> - 具体内容)
            defaultLogger->set_pattern("[%Y-%m-%d %H:%M:%S.%e][%P:%t][%l]%v");

            // 设置当出发debug或更严重的错误时立刻刷新日志到disk
            defaultLogger->flush_on(logLevel);

            spdlog::set_default_logger(defaultLogger);
        } catch (...) {
            spdlog::drop_all();
        }
    };
};
