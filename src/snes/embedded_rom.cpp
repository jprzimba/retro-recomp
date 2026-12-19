#include "snes/embedded_rom.h"
#include "common/paths.h"
#include <windows.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace RetroRecomp::snes {
namespace {
// Distinct from the Mega Drive MDROM1 magic: a trailer is only recognised as
// SNES when the eight bytes spell SNESROM1.
constexpr char kMagic[8] = { 'S', 'N', 'E', 'S', 'R', 'O', 'M', '1' };
constexpr std::streamoff kTrailerSize =
    static_cast<std::streamoff>(sizeof(u64) + 64 + sizeof(kMagic));

std::string normalizedSha(const std::string& sha256) {
    std::string sha = sha256;
    if (sha.size() > 64) sha.resize(64);
    if (sha.size() < 64) sha.append(64 - sha.size(), '0');
    return sha;
}
} // namespace

bool appendEmbeddedSnesRom(const std::string& sourceExe, const std::string& destination,
                           const std::vector<u8>& romData, const std::string& sha256,
                           std::string& error) {
    if (romData.empty()) {
        error = "ROM data is empty";
        return false;
    }
    if (romData.size() > kSnesEmbeddedRomLimit) {
        error = "ROM is too large to embed";
        return false;
    }

    std::error_code ec;
    if (std::filesystem::exists(toWide(destination), ec) &&
        std::filesystem::equivalent(toWide(sourceExe), toWide(destination), ec)) {
        error = "source and destination executables are the same file";
        return false;
    }

    std::ifstream in(toWide(sourceExe), std::ios::binary);
    if (!in) {
        error = "cannot open game executable";
        return false;
    }

    const std::string temp = destination + ".tmp";
    std::filesystem::remove(toWide(temp), ec);
    std::ofstream out(toWide(temp), std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "cannot create release executable";
        return false;
    }

    std::vector<char> buffer(64 * 1024);
    while (in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize got = in.gcount();
        if (got > 0) out.write(buffer.data(), got);
    }
    if (in.bad() || !out) {
        out.close();
        std::filesystem::remove(toWide(temp), ec);
        error = "failed while copying the game executable";
        return false;
    }

    const u64 size = romData.size();
    const std::string sha = normalizedSha(sha256);
    out.write(reinterpret_cast<const char*>(romData.data()),
              static_cast<std::streamsize>(romData.size()));
    out.write(reinterpret_cast<const char*>(&size), sizeof(size));
    out.write(sha.data(), static_cast<std::streamsize>(sha.size()));
    out.write(kMagic, sizeof(kMagic));
    out.flush();
    const bool writeOk = static_cast<bool>(out);
    out.close();
    if (!writeOk) {
        std::filesystem::remove(toWide(temp), ec);
        error = "failed while writing the embedded ROM";
        return false;
    }

    if (!MoveFileExW(toWide(temp).c_str(), toWide(destination).c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(toWide(temp), ec);
        error = "cannot finalize the release executable (is the game running?)";
        return false;
    }
    return true;
}

SnesEmbeddedRom readEmbeddedSnesRom(const std::string& exePath) {
    SnesEmbeddedRom result;
    std::ifstream in(toWide(exePath), std::ios::binary);
    if (!in) return result;
    in.seekg(0, std::ios::end);
    const std::streamoff fileSize = in.tellg();
    if (fileSize < kTrailerSize) return result;

    in.seekg(fileSize - kTrailerSize);
    u64 size = 0;
    char sha[64]{};
    char magic[sizeof(kMagic)]{};
    in.read(reinterpret_cast<char*>(&size), sizeof(size));
    in.read(sha, 64);
    in.read(magic, sizeof(kMagic));
    if (!in || std::memcmp(magic, kMagic, sizeof(kMagic)) != 0) return result;
    if (size == 0 || size > kSnesEmbeddedRomLimit ||
        static_cast<std::streamoff>(size) > fileSize - kTrailerSize) {
        return result;
    }

    in.seekg(fileSize - kTrailerSize - static_cast<std::streamoff>(size));
    result.data.resize(static_cast<size_t>(size));
    in.read(reinterpret_cast<char*>(result.data.data()), static_cast<std::streamsize>(size));
    if (!in) {
        result.data.clear();
        return result;
    }
    result.present = true;
    result.sha256.assign(sha, strnlen_s(sha, 64));
    return result;
}

std::string readEmbeddedSnesRomHash(const std::string& exePath) {
    std::ifstream in(toWide(exePath), std::ios::binary);
    if (!in) return {};
    in.seekg(0, std::ios::end);
    const std::streamoff fileSize = in.tellg();
    if (fileSize < kTrailerSize) return {};
    in.seekg(fileSize - kTrailerSize);
    u64 size = 0;
    char sha[64]{};
    char magic[sizeof(kMagic)]{};
    in.read(reinterpret_cast<char*>(&size), sizeof(size));
    in.read(sha, 64);
    in.read(magic, sizeof(kMagic));
    if (!in || std::memcmp(magic, kMagic, sizeof(kMagic)) != 0) return {};
    if (size == 0 || size > kSnesEmbeddedRomLimit ||
        static_cast<std::streamoff>(size) > fileSize - kTrailerSize) {
        return {};
    }
    return std::string(sha, strnlen_s(sha, 64));
}
} // namespace RetroRecomp::snes
