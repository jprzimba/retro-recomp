#include "common/paths.h"
#include <windows.h>
#include <filesystem>

namespace md {
std::string executableDirectory() {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (!n) return currentDirectory();
    std::filesystem::path p(buf);
    return toUtf8(p.parent_path().wstring());
}

std::string currentDirectory() {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetCurrentDirectoryW(static_cast<DWORD>(std::size(buf)), buf);
    if (!n) return ".";
    return toUtf8(buf);
}

std::string joinPath(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return (std::filesystem::path(toWide(a)) / toWide(b)).string();
}

std::string findProjectRoot() {
    std::vector<std::filesystem::path> starts;
    starts.push_back(std::filesystem::path(toWide(executableDirectory())));
    starts.push_back(std::filesystem::path(toWide(currentDirectory())));
    for (auto& start : starts) {
        std::filesystem::path p = start;
        for (int i = 0; i < 6; ++i) {
            if (std::filesystem::exists(p / "Shinobi III.bin") ||
                std::filesystem::exists(p / "CMakeLists.txt"))
                return p.string();
            if (!p.has_parent_path()) break;
            auto parent = p.parent_path();
            if (parent == p) break;
            p = parent;
        }
    }
    return {};
}

bool ensureDirectory(const std::string& path) {
    std::error_code ec;
    if (std::filesystem::exists(path)) return true;
    std::filesystem::create_directory(path, ec);
    return !ec;
}

std::string fileName(const std::string& path) {
    return std::filesystem::path(toWide(path)).filename().string();
}

std::string fileExtensionLower(const std::string& path) {
    std::string ext = std::filesystem::path(toWide(path)).extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string toUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    if (n) WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}
} // namespace md
