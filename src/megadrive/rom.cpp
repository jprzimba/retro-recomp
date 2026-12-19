#include "megadrive/rom.h"
#include "common/platform_id.h"
#include "common/sha256.h"
#include "common/paths.h"
#include <fstream>
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace RetroRecomp {
namespace {
// SMD (Super Magic Drive) dumps carry a 512-byte header (signature word
// $AABB at offset 8) followed by 16 KB blocks whose first half holds the
// ROM's odd bytes and whose second half holds the even bytes. Converting
// on load makes the SHA-256 and GameId identification match the raw dump.
constexpr size_t kSmdHeaderSize = 512;
constexpr size_t kSmdBlockSize = 0x4000;

bool hasSmdExtension(const std::string& name) {
    if (name.size() < 4) return false;
    std::string ext = name.substr(name.size() - 4);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".smd";
}

bool deinterleaveSmd(const std::vector<u8>& smd, std::vector<u8>& raw) {
    if (smd.size() <= kSmdHeaderSize || ((smd.size() - kSmdHeaderSize) % 2) != 0) return false;
    const u8* payload = smd.data() + kSmdHeaderSize;
    const size_t payloadSize = smd.size() - kSmdHeaderSize;
    raw.assign(payloadSize, 0);
    for (size_t base = 0; base < payloadSize; base += kSmdBlockSize) {
        const size_t block = std::min(kSmdBlockSize, payloadSize - base);
        const size_t half = block / 2;
        const u8* oddBytes = payload + base;
        const u8* evenBytes = payload + base + half;
        for (size_t i = 0; i < half; ++i) {
            raw[base + i * 2] = evenBytes[i];
            raw[base + i * 2 + 1] = oddBytes[i];
        }
    }
    return true;
}

// Replaces an SMD image with its raw bytes. Content signature wins; a
// ".smd" file name is accepted too when the converted image validates.
void normalizeRomImage(std::vector<u8>& data, const std::string& name, const std::string& path) {
    const bool signature = data.size() > kSmdHeaderSize && data[8] == 0xAA && data[9] == 0xBB;
    if (!signature && !hasSmdExtension(name) && !hasSmdExtension(path)) return;
    // Copier headers of SNES dumps can themselves start with the SMD $AABB
    // marker (Super Mario World's .smc does), but an image with a valid SNES
    // internal header is never an interleaved Mega Drive dump: deinterleaving
    // it would destroy the ROM. Content evidence (the header) beats the
    // signature here; see common/platform_id.h.
    if (hasSnesInternalHeader(data)) return;
    std::vector<u8> raw;
    if (!deinterleaveSmd(data, raw)) return;
    if (signature) {
        data = std::move(raw);
        return;
    }
    RomHeader probe;
    std::string err;
    if (validateRom(raw, probe, err)) data = std::move(raw);
}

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
    if (data.size() < 0x200) {
        error = "ROM is smaller than the 512-byte header";
        return false;
    }
    if (data.size() % 2) {
        error = "ROM size is not a multiple of 2 bytes";
        return false;
    }
    std::string system = field(data, 0x100, 16);
    // The SEGA signature is header metadata: the hardware never checks
    // it, and headerless images exist whose $100-$1FF is executable code
    // (Zany Golf's dump: a trampoline dispatch sits where the header
    // would be, and the image boots in Kega Fusion). Missing signature
    // is therefore a warning, not a rejection: skip the header fields
    // (they would be read out of code bytes) and let the reset-vector
    // sanity checks below decide validity.
    const bool hasSignature = system.rfind("SEGA", 0) == 0 || data[0x100] == 'S';
    if (!hasSignature) {
        out.validationMessage += "Missing SEGA signature at 0x100 (headerless image). ";
    } else {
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
        if (data.size() >= 0x1BC && data[0x1B0] == 'R' && data[0x1B1] == 'A') {
            out.sramType = data[0x1B2];
            out.sramStart = readBE32(data.data() + 0x1B4) & 0xFFFFFF;
            out.sramEnd = readBE32(data.data() + 0x1B8) & 0xFFFFFF;
            out.sramPresent = out.sramEnd >= out.sramStart;
        }
        out.region = field(data, 0x1F0, 16);

        std::string regionUpper = out.region;
        for (char& c : regionUpper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        out.pal = regionUpper.find('E') != std::string::npos && regionUpper.find('J') == std::string::npos;
    } // hasSignature

    u32 sp = readBE32(data.data() + 0);
    u32 entry = readBE32(data.data() + 4);
    if (sp < 0xFF0000 || sp > 0xFFFFFF)
        out.validationMessage += "Initial stack pointer is unusual (0x" +
            [&] { char b[16]; std::snprintf(b, sizeof b, "%08X", sp); return std::string(b); }() + "). ";
    if (entry < kMinRomCodeAddress || entry >= data.size() || (entry & 1))
        out.validationMessage += "Reset vector is outside ROM or unaligned. ";
    if (hasSignature && out.checksum != computeRomChecksum(data))
        out.validationMessage += "Stored checksum does not match the computed ROM checksum. ";

    out.valid = entry >= kMinRomCodeAddress && entry < data.size() && !(entry & 1);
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
    normalizeRomImage(data, fileName, path);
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
    normalizeRomImage(data, fileName, path);
    sha256 = sha256Hex(data.data(), data.size());
    checksumComputed = computeRomChecksum(data);
    std::string err;
    validateRom(data, header, err);
    return true;
}
} // namespace RetroRecomp
