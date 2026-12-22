#include "core/Logger.h"

#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace catorar {

Logger& Logger::instance() {
    static Logger inst;
    return inst;
}

void Logger::setEnabled(bool enabled) {
    std::lock_guard<std::mutex> lk(mu_);
    enabled_ = enabled;
}

void Logger::setMinLevel(LogLevel level) {
    std::lock_guard<std::mutex> lk(mu_);
    minLevel_ = level;
}

void Logger::setLogFile(const std::filesystem::path& path) {
    std::lock_guard<std::mutex> lk(mu_);
    logPath_ = path;
}

void Logger::log(LogLevel level, const std::string& category, const std::string& message) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!enabled_ || level < minLevel_ || logPath_.empty()) return;

    std::error_code ec;
    if (logPath_.has_parent_path()) {
        std::filesystem::create_directories(logPath_.parent_path(), ec);
    }
    std::ofstream out(logPath_, std::ios::app);
    if (!out) return;

    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &tt);
#else
    localtime_r(&tt, &tmBuf);
#endif
    const char* lvl = "INFO";
    if (level == LogLevel::Debug) lvl = "DEBUG";
    else if (level == LogLevel::Warning) lvl = "WARN";
    else if (level == LogLevel::Error) lvl = "ERROR";

    out << std::put_time(&tmBuf, "%Y-%m-%d %H:%M:%S")
        << " [" << lvl << "] [" << category << "] " << message << "\n";
}

} // namespace catorar
