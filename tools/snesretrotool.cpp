// snesretrotool - SNES platform diagnostics (separate from the Mega Drive
// retrotool). Today it validates and reports the ROM container; the 65C816
// decoder/analysis/JIT commands are planned (docs/SNES_CPU.md,
// docs/SNES_ARCHITECTURE.md).
#include "snes/rom.h"
#include <cstdio>
#include <string>

namespace {

void printUsage() {
    std::printf("Usage:\n"
                "  snesretrotool info <rom>\n"
                "  snesretrotool validate <rom>\n");
}

void printInfo(const RetroRecomp::snes::SnesRom& rom) {
    const RetroRecomp::snes::SnesRomInfo& i = rom.info;
    std::printf("ROM:              %s\n", rom.fileName.c_str());
    std::printf("Size:             %u bytes%s\n", rom.size(),
                rom.hadCopierHeader ? " (512-byte SMC copier header stripped)" : "");
    std::printf("SHA-256:          %s\n", rom.sha256.c_str());
    std::printf("Map mode:         %s%s\n", RetroRecomp::snes::snesMapModeName(i.mapMode),
                i.fastRom ? " (FastROM)" : "");
    std::printf("Header offset:    $%06X\n", i.headerOffset);
    std::printf("Title:            %s\n", i.title.c_str());
    std::printf("Cartridge type:   $%02X\n", i.cartType);
    std::printf("ROM size:         code $%02X -> %u bytes\n", i.romSizeCode, i.romSize);
    std::printf("SRAM size:        code $%02X -> %u bytes\n", i.sramSizeCode, i.sramSize);
    std::printf("Region:           $%02X (%s)\n", i.region, i.regionName.c_str());
    std::printf("Developer:        $%02X\n", i.developer);
    std::printf("Version:          $%02X\n", i.version);
    std::printf("Checksum:         stored %04X (complement %04X, pair %s), computed %04X (%s)\n",
                i.checksum, i.checksumComplement, i.checksumPairValid ? "OK" : "BAD",
                i.checksumComputed, i.checksumMatches ? "match" : "MISMATCH");
    std::printf("Native reset:     $%04X\n", i.nativeResetVector);
    std::printf("Emulation reset:  $%04X\n", i.emulationResetVector);
    std::printf("Validation:       %s\n", i.valid ? "VALID" : "INVALID");
    if (!i.validationMessage.empty()) std::printf("Message:          %s\n", i.validationMessage.c_str());
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        printUsage();
        return 2;
    }
    const std::string cmd = argv[1];
    const std::string romPath = argv[2];

    RetroRecomp::snes::SnesRom rom;
    std::string error;
    if (!rom.load(romPath)) {
        std::fprintf(stderr, "snesretrotool: cannot load %s (%s)\n", romPath.c_str(),
                     error.empty() ? rom.info.validationMessage.c_str() : error.c_str());
        return 1;
    }

    if (cmd == "info") {
        printInfo(rom);
        return rom.info.valid ? 0 : 1;
    }
    if (cmd == "validate") {
        std::printf("%s: %s\n", rom.fileName.c_str(), rom.info.valid ? "VALID" : "INVALID");
        if (!rom.info.validationMessage.empty()) std::printf("%s\n", rom.info.validationMessage.c_str());
        return rom.info.valid ? 0 : 1;
    }

    printUsage();
    return 2;
}
