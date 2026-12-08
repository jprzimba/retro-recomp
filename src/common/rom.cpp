#include "common/rom.h"
#include "common/sha256.h"
#include "common/paths.h"
#include <fstream>
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace md {
namespace {
std::string field(const std::vector<u8>& d, u32 off, u32 len) {
    if (off >= d.size()) return {};
    u32 n = std::min<u32>(len, static_cast<u32>(d.size()) - off);
    std::string s(reinterpret_cast<const char*>(d.data() + off), n);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\0')) s.pop_back();
    size_t first = s.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    return s.substr(first);
}
} // namespace

u16 computeRomChecksum(const std::vector<u8>& data) {
    u32 sum = 0;
    for (size_t i = 0x200; i + 1 < data.size(); i += 2)
        sum += (u32(data[i]) << 8) | data[i + 1];
    return static_cast<u16>(sum);
}

bool validateRom(const std::vector<u8>& data, RomHeader& out, std::string& error) {
    out = {};
    if (data.size() < 0x200) { error = "ROM is smaller than the 512-byte header"; return false; }
    if (data.size() % 2) { error = "ROM size is not a multiple of 2 bytes"; return false; }
    std::string system = field(data, 0x100, 16);
    if (system.rfind("SEGA", 0) != 0 && data[0x100] != 'S') {
        error = "Missing SEGA signature at 0x100";
        return false;
    }
    out.systemName = system;
    out.copyright = field(data, 0x110, 16);
    out.domesticName = field(data, 0x120, 48);
    out.internationalName = field(data, 0x150, 48);
    out.serial = field(data, 0x180, 14);
    out.checksum = readBE16(data.data() + 0x18E);
    out.ioSupport = field(data, 0x190, 16);
    out.romStart = readBE32(data.data() + 0x1A0);
    out.romEnd = readBE32(data.data() + 0x1A4);
    out.ramStart = readBE32(data.data() + 0x1A8);
    out.ramEnd = readBE32(data.data() + 0x1AC);
    out.region = field(data, 0x1F0, 16);

    std::string regionUpper = out.region;
    for (char& c : regionUpper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    out.pal = regionUpper.find('E') != std::string::npos && regionUpper.find('J') == std::string::npos;

    u32 sp = readBE32(data.data() + 0);
    u32 entry = readBE32(data.data() + 4);
    if (sp < 0xFF0000 || sp > 0xFFFFFF)
        out.validationMessage += "Initial stack pointer is unusual (0x" +
            [&]{ char b[16]; std::snprintf(b, sizeof b, "%08X", sp); return std::string(b); }() + "). ";
    if (entry < 0x200 || entry >= data.size() || (entry & 1))
        out.validationMessage += "Reset vector is outside ROM or unaligned. ";
    if (out.checksum != computeRomChecksum(data))
        out.validationMessage += "Stored checksum does not match the computed ROM checksum. ";

    out.valid = entry >= 0x200 && entry < data.size() && !(entry & 1);
    if (!out.valid) error = "ROM reset vector is invalid; the image cannot be executed";
    return out.valid;
}

bool Rom::load(const std::string& p) {
    path = p;
    fileName = p;
    size_t slash = fileName.find_last_of("\\/");
    if (slash != std::string::npos) fileName = fileName.substr(slash + 1);
    std::ifstream f(toWide(p), std::ios::binary | std::ios::ate);
    if (!f) return false;
    auto sz = f.tellg();
    if (sz <= 0 || sz > 32 * 1024 * 1024) return false;
    data.resize(static_cast<size_t>(sz));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(data.data()), sz);
    if (!f) return false;
    sha256 = sha256Hex(data.data(), data.size());
    checksumComputed = computeRomChecksum(data);
    std::string err;
    validateRom(data, header, err);
    return true;
}

bool Rom::loadFromMemory(std::vector<u8> bytes, const std::string& sourceName) {
    if (bytes.size() < 0x200 || bytes.size() > 32 * 1024 * 1024) return false;
    data = std::move(bytes);
    path = sourceName;
    fileName = sourceName;
    size_t slash = fileName.find_last_of("\\/");
    if (slash != std::string::npos) fileName = fileName.substr(slash + 1);
    sha256 = sha256Hex(data.data(), data.size());
    checksumComputed = computeRomChecksum(data);
    std::string err;
    validateRom(data, header, err);
    return true;
}
} // namespace md
