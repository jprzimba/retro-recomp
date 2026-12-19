#pragma once
#include "common/types.h"

namespace RetroRecomp {
	// Directory containing the running executable (no trailing separator).
	std::string executableDirectory();
	// Working directory.
	std::string currentDirectory();
	// Locate the project root by walking up from the executable and cwd looking for
	// Shinobi III.bin / CMakeLists.txt. Returns an empty string if not found.
	std::string findProjectRoot();
	// Join two path fragments with a native separator.
	std::string joinPath(const std::string &a, const std::string &b);
	// Create a directory (non-recursive). Returns true if it exists afterwards.
	bool ensureDirectory(const std::string &path);
	std::string fileName(const std::string &path);
	std::string fileExtensionLower(const std::string &path);
	// UTF-8 <-> UTF-16 helpers for Win32 APIs.
	std::wstring toWide(const std::string &s);
	std::string toUtf8(const std::wstring &s);
	// ROM header name fields are ASCII on international dumps and Shift-JIS
	// on Japanese ones. ASCII goes through toWide; anything else is decoded
	// as strict Shift-JIS (CP932). Returns empty when the bytes are neither.
	std::wstring headerNameToWide(const std::string &name);
} // namespace RetroRecomp
