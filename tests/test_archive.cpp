#include "test_framework.h"
#include "common/archive.h"
#include "common/crc32.h"
#include "common/paths.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;

namespace {

void appendLE16(std::vector<u8>& out, u16 value) {
    out.push_back(static_cast<u8>(value & 0xFF));
    out.push_back(static_cast<u8>(value >> 8));
}

void appendLE32(std::vector<u8>& out, u32 value) {
    out.push_back(static_cast<u8>(value & 0xFF));
    out.push_back(static_cast<u8>((value >> 8) & 0xFF));
    out.push_back(static_cast<u8>((value >> 16) & 0xFF));
    out.push_back(static_cast<u8>((value >> 24) & 0xFF));
}

// Minimal stored (uncompressed) ZIP writer used to exercise archive extraction
// without depending on an external zip tool at test time.
std::vector<u8> makeStoredZip(const std::vector<std::pair<std::string, std::vector<u8>>>& entries) {
    struct Central {
        std::string name;
        u32 crc = 0;
        u32 size = 0;
        u32 offset = 0;
    };
    std::vector<u8> out;
    std::vector<Central> central;
    for (const auto& entry : entries) {
        const u32 crc = crc32(entry.second.data(), entry.second.size());
        const u32 offset = static_cast<u32>(out.size());
        central.push_back({ entry.first, crc, static_cast<u32>(entry.second.size()), offset });
        appendLE32(out, 0x04034B50u); // local file header
        appendLE16(out, 20);          // version needed
        appendLE16(out, 0);           // flags
        appendLE16(out, 0);           // method: stored
        appendLE16(out, 0);           // mod time
        appendLE16(out, 0);           // mod date
        appendLE32(out, crc);
        appendLE32(out, static_cast<u32>(entry.second.size()));
        appendLE32(out, static_cast<u32>(entry.second.size()));
        appendLE16(out, static_cast<u16>(entry.first.size()));
        appendLE16(out, 0);           // extra length
        out.insert(out.end(), entry.first.begin(), entry.first.end());
        out.insert(out.end(), entry.second.begin(), entry.second.end());
    }
    const u32 centralOffset = static_cast<u32>(out.size());
    for (const Central& entry : central) {
        appendLE32(out, 0x02014B50u); // central directory header
        appendLE16(out, 20);          // version made by
        appendLE16(out, 20);          // version needed
        appendLE16(out, 0);           // flags
        appendLE16(out, 0);           // method
        appendLE16(out, 0);           // mod time
        appendLE16(out, 0);           // mod date
        appendLE32(out, entry.crc);
        appendLE32(out, entry.size);
        appendLE32(out, entry.size);
        appendLE16(out, static_cast<u16>(entry.name.size()));
        appendLE16(out, 0);           // extra length
        appendLE16(out, 0);           // comment length
        appendLE16(out, 0);           // disk number start
        appendLE16(out, 0);           // internal attributes
        appendLE32(out, 0);           // external attributes
        appendLE32(out, entry.offset);
        out.insert(out.end(), entry.name.begin(), entry.name.end());
    }
    const u32 centralSize = static_cast<u32>(out.size()) - centralOffset;
    appendLE32(out, 0x06054B50u); // end of central directory
    appendLE16(out, 0);
    appendLE16(out, 0);
    appendLE16(out, static_cast<u16>(central.size()));
    appendLE16(out, static_cast<u16>(central.size()));
    appendLE32(out, centralSize);
    appendLE32(out, centralOffset);
    appendLE16(out, 0);           // comment length
    return out;
}

bool writeBytes(const std::filesystem::path& path, const std::vector<u8>& bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) {
        return false;
    }
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(f);
}

std::vector<u8> readBytes(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        return {};
    }
    const auto size = f.tellg();
    if (size <= 0) {
        return {};
    }
    std::vector<u8> out(static_cast<size_t>(size));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return out;
}

} // namespace

TEST(archive_path_and_rom_extension_detection) {
    EXPECT_TRUE(isArchivePath("game.zip"));
    EXPECT_TRUE(isArchivePath("game.RAR"));
    EXPECT_TRUE(isArchivePath("dir/game.7z"));
    EXPECT_FALSE(isArchivePath("game.smc"));
    EXPECT_FALSE(isArchivePath("game.zip.smc"));

    EXPECT_TRUE(isRomImageExtension("game.bin"));
    EXPECT_TRUE(isRomImageExtension("game.MD"));
    EXPECT_TRUE(isRomImageExtension("game.smc"));
    EXPECT_TRUE(isRomImageExtension("game.sfc"));
    EXPECT_TRUE(isRomImageExtension("game.cue"));
    EXPECT_TRUE(isRomImageExtension("game.iso"));
    EXPECT_FALSE(isRomImageExtension("readme.txt"));
    EXPECT_FALSE(isRomImageExtension("game.zip"));
}

TEST(archive_extracts_multi_file_zip_to_cache) {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "retrotests_archive";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    const std::filesystem::path zipPath = root / "sample.zip";
    const std::vector<u8> alpha = { 0x11, 0x22, 0x33, 0x44 };
    const std::vector<u8> notes = { 'h', 'i', '\n' };
    EXPECT_TRUE(writeBytes(zipPath, makeStoredZip({ { "alpha.smc", alpha }, { "notes.txt", notes } })));

    std::vector<std::string> files;
    std::string directory;
    std::string error;
    const std::filesystem::path cacheRoot = root / "cache";
    EXPECT_TRUE(extractArchiveCached(zipPath.string(), cacheRoot.string(), files, directory, error));
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(files.size(), static_cast<size_t>(2));
    EXPECT_TRUE(!directory.empty());
    EXPECT_TRUE(std::filesystem::exists(std::filesystem::path(toWide(directory)) / L".complete", ec));
    std::sort(files.begin(), files.end());
    EXPECT_TRUE(fileName(files[0]) == "alpha.smc");
    EXPECT_TRUE(fileName(files[1]) == "notes.txt");
    EXPECT_TRUE(readBytes(toWide(files[0])) == alpha);
    EXPECT_TRUE(readBytes(toWide(files[1])) == notes);

    // A second request reuses the cached extraction.
    std::vector<std::string> cachedFiles;
    std::string cachedDirectory;
    std::string cachedError;
    EXPECT_TRUE(extractArchiveCached(zipPath.string(), cacheRoot.string(), cachedFiles, cachedDirectory, cachedError));
    EXPECT_TRUE(cachedDirectory == directory);
    EXPECT_EQ(cachedFiles.size(), static_cast<size_t>(2));

    // Unsupported extensions and missing archives fail cleanly.
    std::vector<std::string> badFiles;
    std::string badDirectory;
    std::string badError;
    EXPECT_FALSE(extractArchiveCached((root / "nope.smc").string(), cacheRoot.string(), badFiles, badDirectory, badError));
    EXPECT_FALSE(badError.empty());
    std::filesystem::remove_all(root, ec);
}

TEST(archive_extracts_real_compressed_rom_archives_when_present) {
    struct Case {
        const char* path;
        size_t expectedFiles;
        size_t expectedRoms;
    };
    const Case cases[] = {
        { "roms\\Super Mario World (U) [!].zip", 1, 1 },
        { "roms\\Donkey Kong Country (U) (V1.2) [!].rar", 1, 1 },
        { "roms\\Daikaijuu Monogatari 2.7z", 2, 2 },
        { "roms\\Super Demo World - The Legend Continues.zip", 2, 1 },
    };
    const std::filesystem::path cacheRoot = std::filesystem::temp_directory_path() / "retrotests_archive_real";
    std::error_code ec;
    for (const Case& c : cases) {
        const std::string archivePath = joinPath(findProjectRoot(), c.path);
        if (!std::filesystem::exists(toWide(archivePath), ec)) {
            continue;
        }
        std::filesystem::remove_all(cacheRoot, ec);
        std::vector<std::string> files;
        std::string directory;
        std::string error;
        EXPECT_TRUE(extractArchiveCached(archivePath, cacheRoot.string(), files, directory, error));
        EXPECT_TRUE(error.empty());
        EXPECT_EQ(files.size(), c.expectedFiles);
        size_t roms = 0;
        for (const std::string& file : files) {
            EXPECT_TRUE(std::filesystem::file_size(toWide(file), ec) > 0);
            if (isRomImageExtension(file)) {
                ++roms;
            }
        }
        EXPECT_EQ(roms, c.expectedRoms);
    }
    std::filesystem::remove_all(cacheRoot, ec);
}
