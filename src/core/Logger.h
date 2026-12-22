#pragma once

#include <filesystem>
#include <mutex>
#include <string>

namespace catorar {

enum class LogLevel {
    Debug = 0,
    Info,
    Warning,
    Error
};

class Logger {
public:
    static Logger& instance();

    void setEnabled(bool enabled);
    void setMinLevel(LogLevel level);
    void setLogFile(const std::filesystem::path& path);
    void log(LogLevel level, const std::string& category, const std::string& message);

private:
    Logger() = default;
    std::mutex mu_;
    bool enabled_ = false;
    LogLevel minLevel_ = LogLevel::Info;
    std::filesystem::path logPath_;
};

#define CATORAR_LOG_INFO(cat, msg) ::catorar::Logger::instance().log(::catorar::LogLevel::Info, (cat), (msg))
#define CATORAR_LOG_WARN(cat, msg) ::catorar::Logger::instance().log(::catorar::LogLevel::Warning, (cat), (msg))
#define CATORAR_LOG_ERR(cat, msg)  ::catorar::Logger::instance().log(::catorar::LogLevel::Error, (cat), (msg))

} // namespace catorar
