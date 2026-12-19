#pragma once
#include "common/types.h"
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>

namespace RetroRecomp {
enum class LogLevel { Debug,
                      Info,
                      Warn,
                      Error };

// Thread-safe logger. A sink can be installed by the launcher to show log text.
class Log {
public:
    using Sink = std::function<void(LogLevel, const std::string&)>;
    static Log& instance();

    void setSink(Sink sink);
    void write(LogLevel level, const std::string& message);
    void setDebugEnabled(bool enabled) { debugEnabled_ = enabled; }
    bool debugEnabled() const { return debugEnabled_; }
    void setFile(const std::string& path);
    const std::vector<std::string>& history() const { return history_; }
    void clearHistory();

private:
    std::mutex mutex_;
    Sink sink_;
    bool debugEnabled_ = false;
    std::vector<std::string> history_;
    std::string filePath_;
    FILE* file_ = nullptr; // opened once in setFile (per-line open/close was a hot-path disaster under exception storms)
};

void logDebug(const char* fmt, ...);
void logInfo(const char* fmt, ...);
void logWarn(const char* fmt, ...);
void logError(const char* fmt, ...);
} // namespace RetroRecomp
