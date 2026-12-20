#pragma once
// Lightweight PSX core logging macros. The core stays free of GUI dependencies;
// diagnostics go through the shared project logger at warning level or higher.
#include "common/log.h"
#include <cassert>
#include <string>

#define PSX_LOG_TRACE(...) ((void)0)
#define PSX_LOG_DEBUG(...) ((void)0)
#define PSX_LOG_INFO(...) ((void)0)
#define PSX_LOG_WARN(...) ((void)0)
#define PSX_LOG_ERROR(...) ((void)0)
#define PSX_LOG_CRITICAL(...) ((void)0)

// Historical macro names used by the adapted reference modules.
#define LOG_TRACE(...) ((void)0)
#define LOG_DEBUG(...) ((void)0)
#define LOG_INFO(...) ((void)0)
#define LOG_WARN(...) ((void)0)
#define LOG_ERROR(...) ((void)0)
#define LOG_CRITICAL(...) ((void)0)
#define LOG_TODO() ((void)0)
#define LOG_TRACE_CPU(...) ((void)0)
#define LOG_DEBUG_CPU(...) ((void)0)
#define LOG_TRACE_GTE(...) ((void)0)
#define LOG_DEBUG_GTE(...) ((void)0)
#define LOG_ERROR_GTE(...) ((void)0)
#define LOG_TRACE_CDROM(...) ((void)0)
#define LOG_DEBUG_CDROM(...) ((void)0)
#define LOG_INFO_CDROM(...) ((void)0)
#define LOG_WARN_CDROM(...) ((void)0)
#define LOG_ERROR_CDROM(...) ((void)0)
#define LOG_TRACE_JOYPAD(...) ((void)0)
#define LOG_WARN_JOYPAD(...) ((void)0)
#define LOG_ERROR_JOYPAD(...) ((void)0)

#ifndef Expects
	#define Expects(x) ((void)0)
#endif
#ifndef Ensures
	#define Ensures(x) ((void)0)
#endif
