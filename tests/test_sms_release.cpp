#include "test_framework.h"
#include "common/sha256.h"
#include "core/mastersystem/embedded_rom.h"
#include "core/mastersystem/release.h"
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::mastersystem;

namespace {

void writeFile(const std::filesystem::path &path, const std::vector<u8> &bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

std::vector<u8> readFile(const std::filesystem::path &path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    const auto size = f.tellg();
    std::vector<u8> bytes(static_cast<size_t>(size));
    f.seekg(0);
    f.read(reinterpret_cast<char *>(bytes.data()), size);
    return bytes;
}

} // namespace

TEST(sms_release_trailer_roundtrip) {
    const auto dir = std::filesystem::temp_directory_path() / "retrorecomp_sms_release_test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const auto hostPath = dir / "host.exe";
    const auto romPath = dir / "game.sms";
    const auto releasePath = dir / "packaged.exe";
    writeFile(hostPath, std::vector<u8> { 'M', 'Z', '-', 'h', 'o', 's', 't' });
    std::vector<u8> rom(0x8000);
    for (size_t i = 0; i < rom.size(); ++i) {
        rom[i] = static_cast<u8>((i * 31u + 7u) & 0xFFu);
    }
    writeFile(romPath, rom);
    const std::string sha = sha256Hex(rom.data(), rom.size());

    std::string error;
    EXPECT_TRUE(appendEmbeddedSmsRom(hostPath.string(), releasePath.string(), romPath.string(), sha, error));
    EXPECT_TRUE(error.empty());
    EXPECT_TRUE(readEmbeddedSmsRomHash(releasePath.string()) == sha);
    const SmsEmbeddedRom embedded = readEmbeddedSmsRom(releasePath.string());
    EXPECT_TRUE(embedded.present);
    EXPECT_TRUE(embedded.sha256 == sha);
    EXPECT_TRUE(embedded.data == rom);

    // A file whose footer is another platform's trailer is rejected.
    const auto notSms = dir / "not_sms.exe";
    {
        const std::string body = "PSXCD100 payload";
        std::ofstream f(notSms, std::ios::binary | std::ios::trunc);
        f.write(body.data(), static_cast<std::streamsize>(body.size()));
        const u64 size = 16;
        f.write(reinterpret_cast<const char *>(&size), sizeof(size));
        const std::string fakeSha(64, 'a');
        f.write(fakeSha.data(), 64);
        f.write("PSXCD100", 8);
    }
    EXPECT_FALSE(readEmbeddedSmsRom(notSms.string()).present);
    EXPECT_TRUE(readEmbeddedSmsRomHash(notSms.string()).empty());
    std::filesystem::remove_all(dir, ec);
}

TEST(sms_release_build_packages_embedded_rom) {
    const auto dir = std::filesystem::temp_directory_path() / "retrorecomp_sms_release_build_test";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const auto hostPath = dir / "smsgame.exe";
    const auto romPath = dir / "Sonic the Hedgehog.sms";
    const auto releaseDir = dir / "ReleaseSMS";
    writeFile(hostPath, std::vector<u8> { 'M', 'Z', '-', 's', 'm', 's', 'g', 'a', 'm', 'e' });
    std::vector<u8> rom(0x4000, 0x5A);
    writeFile(romPath, rom);
    const std::string sha = sha256Hex(rom.data(), rom.size());

    std::string error;
    EXPECT_TRUE(writeSmsReleaseBuild(hostPath.string(), releaseDir.string(), romPath.string(), sha, error));
    EXPECT_TRUE(error.empty());
    const std::string releaseExe = smsReleaseExePath(romPath.string(), releaseDir.string());
    EXPECT_TRUE(std::filesystem::path(releaseExe).filename().string() == "Sonic the Hedgehog.exe");
    EXPECT_TRUE(std::filesystem::exists(releaseExe, ec));
    EXPECT_TRUE(std::filesystem::exists(releaseDir / "README.txt", ec));
    EXPECT_TRUE(smsReleaseBuildMatches(releaseDir.string(), romPath.string(), sha));
    EXPECT_FALSE(smsReleaseBuildMatches(releaseDir.string(), romPath.string(), std::string(64, 'b')));
    EXPECT_FALSE(smsReleaseBuildMatches(releaseDir.string(), romPath.string(), ""));

    const SmsEmbeddedRom embedded = readEmbeddedSmsRom(releaseExe);
    EXPECT_TRUE(embedded.present);
    EXPECT_TRUE(embedded.data == rom);
    std::filesystem::remove_all(dir, ec);
}
