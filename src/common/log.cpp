#include "common/log.h"
#include <cstdarg>
#include <cstdio>
#include <ctime>

namespace RetroRecomp {
	namespace {
		std::string format(const char* fmt, va_list args) {
			va_list copy;
			va_copy(copy, args);
			int n = std::vsnprintf(nullptr, 0, fmt, copy);
			va_end(copy);
			if (n <= 0) {
				return {};
			}
			std::string out(static_cast<size_t>(n), '\0');
			std::vsnprintf(out.data(), out.size() + 1, fmt, args);
			return out;
		}
		const char* levelName(LogLevel l) {
			switch (l) {
				case LogLevel::Debug:
					return "DEBUG";
				case LogLevel::Info:
					return "INFO";
				case LogLevel::Warn:
					return "WARN";
				case LogLevel::Error:
					return "ERROR";
			}
			return "?";
		}
	} // namespace

	Log &Log::instance() {
		static Log log;
		return log;
	}

	void Log::setSink(Sink sink) {
		std::lock_guard lock(mutex_);
		sink_ = std::move(sink);
	}

	void Log::setFile(const std::string &path) {
		std::lock_guard lock(mutex_);
		if (file_) {
			std::fclose(file_);
			file_ = nullptr;
		}
		filePath_ = path;
		if (!filePath_.empty()) {
			file_ = std::fopen(filePath_.c_str(), "a");
		}
	}

	void Log::write(LogLevel level, const std::string &message) {
		if (level == LogLevel::Debug && !debugEnabled_) {
			return;
		}
		char stamp[32] = {};
		std::time_t t = std::time(nullptr);
		std::tm tm {};
		localtime_s(&tm, &t);
		std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &tm);
		std::string line = std::string("[") + stamp + "] " + levelName(level) + ": " + message;

		std::lock_guard lock(mutex_);
		history_.push_back(line);
		if (history_.size() > 4000) {
			history_.erase(history_.begin(), history_.begin() + 1000);
		}
		if (sink_) {
			sink_(level, line);
		}
		if (file_) {
			std::fprintf(file_, "%s\n", line.c_str());
			std::fflush(file_);
		}
	}

	void Log::clearHistory() {
		std::lock_guard lock(mutex_);
		history_.clear();
	}

	void logDebug(const char* fmt, ...) {
		va_list a;
		va_start(a, fmt);
		Log::instance().write(LogLevel::Debug, format(fmt, a));
		va_end(a);
	}
	void logInfo(const char* fmt, ...) {
		va_list a;
		va_start(a, fmt);
		Log::instance().write(LogLevel::Info, format(fmt, a));
		va_end(a);
	}
	void logWarn(const char* fmt, ...) {
		va_list a;
		va_start(a, fmt);
		Log::instance().write(LogLevel::Warn, format(fmt, a));
		va_end(a);
	}
	void logError(const char* fmt, ...) {
		va_list a;
		va_start(a, fmt);
		Log::instance().write(LogLevel::Error, format(fmt, a));
		va_end(a);
	}
} // namespace RetroRecomp
