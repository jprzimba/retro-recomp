// snesretrotool - SNES platform diagnostics (separate from the Mega Drive
// retrotool). Commands: info/validate (ROM container), analyze and disasm
// (65C816 frontend). The JIT/hardware commands are planned
// (docs/SNES_ARCHITECTURE.md).
#include "core/snes/bus.h"
#include "core/snes/cpu/analysis.h"
#include "core/snes/cpu/decoder.h"
#include "core/snes/cpu/disasm.h"
#include "core/snes/cpu/interp.h"
#include "common/paths.h"
#include "core/snes/machine.h"
#include "core/snes/recompiler/recompiler.h"
#include "core/snes/settings.h"
#include "core/snes/release.h"
#include "core/snes/rom.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::snes;

namespace {

void printUsage() {
    std::printf("Usage:\n"
                "  snesretrotool info <rom>\n"
                "  snesretrotool validate <rom>\n"
                "  snesretrotool analyze <rom>\n"
                "  snesretrotool disasm <rom> [bank:pc] [count]\n"
                "  snesretrotool run <rom> [instructions]\n"
                "  snesretrotool frames <rom> [frames] [--interp] [--shot file.ppm] [--input script]\n"
                "                      [--wav file.wav] [--sram file.srm] [--music N] [--sfx N] [--hq] [--bass]\n"
                "                      [--sfa2-fast-fight] [--sfa2-fight-delay]\n"
                "  snesretrotool convert <rom>\n");
}

void printInfo(const SnesRom& rom) {
    const SnesRomInfo& i = rom.info;
    std::printf("ROM:              %s\n", rom.fileName.c_str());
    std::printf("Size:             %u bytes%s\n", rom.size(),
                rom.hadCopierHeader ? " (512-byte SMC copier header stripped)" : "");
    std::printf("SHA-256:          %s\n", rom.sha256.c_str());
    std::printf("Map mode:         %s%s\n", snesMapModeName(i.mapMode),
                i.fastRom ? " (FastROM)" : "");
    std::printf("Header offset:    $%06X\n", i.headerOffset);
    std::printf("Title:            %s\n", i.title.c_str());
    std::printf("Cartridge type:   $%02X%s\n", i.cartType,
                i.sdd1 ? " (S-DD1 decompression + MMC)" : "");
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

bool parseAddress(const std::string& text, u32& out) {
    std::string s = text;
    if (!s.empty() && s[0] == '$') s.erase(0, 1);
    const size_t colon = s.find(':');
    try {
        if (colon != std::string::npos) {
            std::string bankText = s.substr(0, colon);
            std::string addrText = s.substr(colon + 1);
            if (!bankText.empty() && bankText[0] == '$') bankText.erase(0, 1);
            if (!addrText.empty() && addrText[0] == '$') addrText.erase(0, 1);
            const unsigned long bank = std::stoul(bankText, nullptr, 16);
            const unsigned long addr = std::stoul(addrText, nullptr, 16);
            out = ((static_cast<u32>(bank) & 0xFF) << 16) | (static_cast<u32>(addr) & 0xFFFF);
        } else {
            out = static_cast<u32>(std::stoul(s, nullptr, 16)) & 0xFFFFFF;
        }
    } catch (...) {
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        printUsage();
        return 2;
    }
    const std::string cmd = argv[1];
    const std::string romPath = argv[2];

    SnesRom rom;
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

    if (cmd == "convert") {
        const std::string root = findProjectRoot();
        const std::string cacheDir = joinPath(root, "snes_cache");
        const SnesRecompileReport report = snesRecompileRom(rom, cacheDir);
        std::printf("Recompile:        %s\n", report.ok ? "OK" : "FAILED");
        if (!report.error.empty()) std::printf("Error:            %s\n", report.error.c_str());
        std::printf("Analysis:         %s (%u instructions, %u block entries, %u indirect, %zu issues)\n",
                    report.analysis.complete ? "COMPLETE" : "INCOMPLETE",
                    report.analysis.instructions, report.analysis.blockEntries,
                    report.analysis.indirectSites, report.analysis.issues.size());
        for (size_t i = 0; i < report.analysis.issues.size() && i < 16; ++i) {
            std::printf("  issue at $%02X:%04X: %s\n", (report.analysis.issues[i].address >> 16) & 0xFF,
                        report.analysis.issues[i].address & 0xFFFF,
                        report.analysis.issues[i].message.c_str());
        }
        std::printf("Native code:      %u blocks precompiled, %u cache hits, %u failed, %llu bytes\n",
                    report.blocksPrecompiled, report.blocksFromCache, report.blocksFailed,
                    static_cast<unsigned long long>(report.nativeCodeBytes));
        std::printf("Cache:            %s\n", report.cachePath.c_str());
        if (!report.ok) return 1;
        const std::string releaseDir = joinPath(root, "ReleaseSNES");
        const std::string gameExe = joinPath(executableDirectory(), "snesgame.exe");
        std::string buildError;
        const bool packaged = writeSnesReleaseBuild(gameExe, releaseDir, romPath, rom.sha256,
                                                    rom.data, report.cachePath, buildError);
        if (!packaged) {
            std::fprintf(stderr, "snesretrotool: release packaging failed: %s\n", buildError.c_str());
            return 1;
        }
        const std::string releaseSettings = joinPath(releaseDir, "settings.ini");
        if (!std::filesystem::exists(toWide(releaseSettings))) {
            SnesSettings settings;
            if (settings.save(releaseSettings))
                std::printf("Release settings: %s (initial defaults)\n", releaseSettings.c_str());
        }
        const std::string exePath = snesReleaseExePath(romPath, releaseDir);
        const bool matches = snesReleaseBuildMatches(releaseDir, romPath, rom.sha256);
        std::printf("Release build:    %s (%s)\n", exePath.c_str(), matches ? "ready" : "MISMATCH");
        return matches ? 0 : 1;
    }

    SnesBus bus;
    if (!bus.load(rom)) {
        std::fprintf(stderr, "snesretrotool: cannot map ROM image (unsupported map mode or invalid container)\n");
        return 1;
    }

    if (cmd == "frames") {
        u32 frameCount = 120;
        bool useJit = true;
        std::string shotPath;
        std::string inputScript;
        std::string wavPath;
        std::string sramPath;
        int musicVolume = 100, sfxVolume = 100;
        bool highQuality = false, bassBoost = false;
        bool sfa2FightDelay = false;
        int argi = 3;
        if (argi < argc && argv[argi][0] != '-') frameCount = static_cast<u32>(std::strtoul(argv[argi++], nullptr, 10));
        for (; argi < argc; ++argi) {
            const std::string a = argv[argi];
            if (a == "--interp") useJit = false;
            else if (a == "--shot" && argi + 1 < argc) shotPath = argv[++argi];
            else if (a == "--input" && argi + 1 < argc) inputScript = argv[++argi];
            else if (a == "--wav" && argi + 1 < argc) wavPath = argv[++argi];
            else if (a == "--sram" && argi + 1 < argc) sramPath = argv[++argi];
            else if (a == "--music" && argi + 1 < argc) musicVolume = std::atoi(argv[++argi]);
            else if (a == "--sfx" && argi + 1 < argc) sfxVolume = std::atoi(argv[++argi]);
            else if (a == "--hq") highQuality = true;
            else if (a == "--bass") bassBoost = true;
            else if (a == "--sfa2-fast-fight" || a == "--sfa2-fight-delay") sfa2FightDelay = true;
        }
        struct InputEvent { u32 start = 0, end = 0; u16 pad = 0; };
        std::vector<InputEvent> inputs;
        {
            size_t pos = 0;
            while (pos < inputScript.size()) {
                size_t comma = inputScript.find(',', pos);
                std::string item = inputScript.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
                unsigned long frame = 0, duration = 1, pad = 0;
                if (std::sscanf(item.c_str(), "%lu:%lu:%li", &frame, &duration,
                                reinterpret_cast<long*>(&pad)) == 3) {
                    inputs.push_back({static_cast<u32>(frame), static_cast<u32>(frame + duration),
                                      static_cast<u16>(pad)});
                }
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        }
        SnesMachine machine;
        machine.setApplySfa2Patches(sfa2FightDelay);
        if (!machine.loadRom(rom)) {
            std::fprintf(stderr, "snesretrotool: cannot map ROM image\n");
            return 1;
        }
        if (sfa2FightDelay) {
            std::printf("SFA2 patches:     %s\n", machine.sfa2PatchesActive() ? "applied" : "not applicable");
        }
        if (!sramPath.empty()) {
            if (machine.bus().loadSramFile(sramPath)) {
                std::printf("SRAM loaded:      %s (%zu bytes)\n", sramPath.c_str(), machine.bus().sram().size());
            }
        }
        machine.setUseJit(useJit);
        machine.setSoundVolumes(musicVolume, sfxVolume);
        machine.setHighQualityAudio(highQuality);
        machine.setBassBoost(bassBoost);
        std::vector<s16> capturedAudio;
        s16 audioPull[1024 * 2];
        for (u32 f = 0; f < frameCount; ++f) {
            u16 pad = 0;
            for (const auto& ev : inputs)
                if (f >= ev.start && f < ev.end) pad |= ev.pad;
            machine.runFrame(pad);
            if (!wavPath.empty()) {
                for (;;) {
                    const u32 got = machine.audioMixer().pull(audioPull, 1024, false);
                    if (got == 0) break;
                    capturedAudio.insert(capturedAudio.end(), audioPull, audioPull + got * 2);
                }
            }
        }
        if (!wavPath.empty()) {
            std::ofstream w(toWide(wavPath), std::ios::binary);
            const u32 dataBytes = static_cast<u32>(capturedAudio.size() * sizeof(s16));
            const u32 riffSize = 36 + dataBytes;
            const u32 fmtSize = 16;
            const u16 format = 1, channels = 2, bits = 16;
            const u16 blockAlign = static_cast<u16>(channels * bits / 8);
            const u32 byteRate = kAudioSampleRate * blockAlign;
            w.write("RIFF", 4);
            w.write(reinterpret_cast<const char*>(&riffSize), 4);
            w.write("WAVEfmt ", 8);
            w.write(reinterpret_cast<const char*>(&fmtSize), 4);
            w.write(reinterpret_cast<const char*>(&format), 2);
            w.write(reinterpret_cast<const char*>(&channels), 2);
            w.write(reinterpret_cast<const char*>(&kAudioSampleRate), 4);
            w.write(reinterpret_cast<const char*>(&byteRate), 4);
            w.write(reinterpret_cast<const char*>(&blockAlign), 2);
            w.write(reinterpret_cast<const char*>(&bits), 2);
            w.write("data", 4);
            w.write(reinterpret_cast<const char*>(&dataBytes), 4);
            if (!capturedAudio.empty())
                w.write(reinterpret_cast<const char*>(capturedAudio.data()), dataBytes);
            std::printf("WAV:              %s (%zu frames)\n", wavPath.c_str(), capturedAudio.size() / 2);
        }
        if (!sramPath.empty()) {
            if (machine.bus().sramDirty() && machine.bus().saveSramFile(sramPath)) {
                std::printf("SRAM saved:       %s (%zu bytes)\n", sramPath.c_str(), machine.bus().sram().size());
            } else if (machine.bus().sramDirty()) {
                std::printf("SRAM save failed: %s\n", sramPath.c_str());
            }
        }
        const SnesCpuState& cpu = machine.cpu();
        std::printf("Frames:           %u (%s)\n", frameCount, useJit ? "JIT" : "reference interpreter");
        std::printf("CPU:              PBR:PC=$%02X:%04X P=$%02X E=%u S=$%04X D=$%04X DBR=$%02X\n",
                    cpu.pbr, cpu.pc, cpu.p, cpu.e, cpu.s, cpu.d, cpu.dbr);
        std::printf("                  A=$%04X X=$%04X Y=$%04X waiting=%u stopped=%u\n",
                    cpu.a, cpu.x, cpu.y, cpu.waiting, cpu.stopped);
        std::printf("NMI:              nmitimen=$%02X vblank=%u nmi=%u\n",
                    machine.nmiEn(), machine.vblankFlag() ? 1 : 0, machine.nmiFlag() ? 1 : 0);
        std::printf("APU:              iplDone=%u entry=$%04X uploaded=%u bytes\n",
                    machine.apu().iplDone() ? 1 : 0, machine.apu().entryPoint(), machine.apu().bytesUploaded());
        const Spc700& spc = machine.apu().spc();
        std::printf("SPC:              PC=$%04X A=$%02X X=$%02X Y=$%02X SP=$%02X PSW=$%02X halted=%u\n",
                    spc.pc(), spc.a(), spc.x(), spc.y(), spc.sp(), spc.psw(), spc.halted() ? 1 : 0);
        std::printf("APU ports:        host=%02X %02X %02X %02X apu=%02X %02X %02X %02X\n",
                    machine.apu().hostPorts()[0], machine.apu().hostPorts()[1],
                    machine.apu().hostPorts()[2], machine.apu().hostPorts()[3],
                    machine.apu().apuPorts()[0], machine.apu().apuPorts()[1],
                    machine.apu().apuPorts()[2], machine.apu().apuPorts()[3]);
        std::printf("Audio:            dspSamples=%llu frames=%llu peak=%d rms=%.2f nonzero=%llu dropped=%llu\n",
                    static_cast<unsigned long long>(machine.apu().dspSamples()),
                    static_cast<unsigned long long>(machine.apu().audioFrames()),
                    machine.apu().audioPeak(), machine.apu().audioRms(),
                    static_cast<unsigned long long>(machine.apu().nonZeroAudioFrames()),
                    static_cast<unsigned long long>(machine.apu().droppedAudioFrames()));
        const SnesJitStats& st = machine.jitStats();
        std::printf("JIT:              blocks=%llu compiled=%llu executed=%llu native=%llu bytes failures=%llu\n",
                    static_cast<unsigned long long>(machine.jit().blocks().size()),
                    static_cast<unsigned long long>(st.blocksCompiled),
                    static_cast<unsigned long long>(st.blocksExecuted),
                    static_cast<unsigned long long>(st.nativeBytes),
                    static_cast<unsigned long long>(st.compileFailures));
        u32 nonBlack = 0;
        for (u32 px : machine.framebuffer().pixels) if ((px & 0x00FFFFFF) != 0) ++nonBlack;
        std::printf("Framebuffer:      %u non-black pixels of %u\n", nonBlack,
                    static_cast<u32>(machine.framebuffer().pixels.size()));
        const SnesFramebuffer& fb = machine.framebuffer();
        std::printf("Active display:   rows %d..%d (%d lines)\n", fb.activeTop,
                    fb.activeBottom > fb.activeTop ? fb.activeBottom - 1 : -1,
                    fb.activeHeight());
        const SnesPpu& ppu = machine.ppu();
        std::printf("PPU:              bgmode=$%02X inidisp=$%02X tm=$%02X ts=$%02X cgwsel=$%02X cgadsub=$%02X "
                    "hdmaen=$%02X w12=$%02X w34=$%02X wobj=$%02X wh=%u/%u/%u/%u wblog=$%02X wojlog=$%02X tmw=$%02X tsw=$%02X fixed=$%02X/%02X/%02X\n",
                    ppu.bgMode(), ppu.inidisp(), ppu.tm(), ppu.ts(), ppu.cgwsel(), ppu.cgadsub(),
                    machine.hdmaEn(),
                    ppu.w12sel(), ppu.w34sel(), ppu.wobjsel(), ppu.wh(0), ppu.wh(1), ppu.wh(2),
                    ppu.wh(3), ppu.wbglog(), ppu.wobjlog(), ppu.tmw(), ppu.tsw(),
                    ppu.fixedR(), ppu.fixedG(), ppu.fixedB());
        for (int ch = 0; ch < 8; ++ch) {
            if (machine.hdmaEn() & (1u << ch)) {
                std::printf("HDMA ch%d:        dmap=$%02X bbad=$%02X table=$%02X:%04X indbank=$%02X data=$%04X\n",
                            ch, machine.dmaReg(ch, 0), machine.dmaReg(ch, 1), machine.dmaReg(ch, 4),
                            machine.dmaReg(ch, 2) | (machine.dmaReg(ch, 3) << 8),
                            machine.dmaReg(ch, 7),
                            machine.dmaReg(ch, 5) | (machine.dmaReg(ch, 6) << 8));
            }
        }
        std::printf("PPU:              bgsc=$%02X/$%02X/$%02X/$%02X ch12=$%02X ch34=$%02X obsel=$%02X "
                    "scroll0=%04X scroll1=%04X scroll2=%04X scroll3=%04X scroll4=%04X scroll5=%04X\n",
                    ppu.bgsc(0), ppu.bgsc(1), ppu.bgsc(2), ppu.bgsc(3), ppu.bg12nba(), ppu.bg34nba(),
                    ppu.obsel(), ppu.scroll(0), ppu.scroll(1), ppu.scroll(2), ppu.scroll(3),
                    ppu.scroll(4), ppu.scroll(5));
        if (!shotPath.empty()) {
            machine.saveScreenshotPpm(shotPath);
            std::printf("Screenshot:       %s\n", shotPath.c_str());
            std::ofstream v(joinPath(findProjectRoot(), "build\\ppu_vram.bin"), std::ios::binary);
            v.write(reinterpret_cast<const char*>(ppu.vram().data()), static_cast<std::streamsize>(ppu.vram().size()));
            std::ofstream c(joinPath(findProjectRoot(), "build\\ppu_cgram.bin"), std::ios::binary);
            c.write(reinterpret_cast<const char*>(ppu.cgram().data()), static_cast<std::streamsize>(ppu.cgram().size() * 2));
            std::ofstream o(joinPath(findProjectRoot(), "build\\ppu_oam.bin"), std::ios::binary);
            o.write(reinterpret_cast<const char*>(ppu.oam().data()), static_cast<std::streamsize>(ppu.oam().size()));
            std::ofstream a(joinPath(findProjectRoot(), "build\\snes_aram.bin"), std::ios::binary);
            a.write(reinterpret_cast<const char*>(machine.apu().aram().data()),
                    static_cast<std::streamsize>(machine.apu().aram().size()));
            std::ofstream w(joinPath(findProjectRoot(), "build\\snes_wram.bin"), std::ios::binary);
            w.write(reinterpret_cast<const char*>(machine.bus().wram().data()),
                    static_cast<std::streamsize>(machine.bus().wram().size()));
        }
        return 0;
    }

    if (cmd == "run") {
        // Reference-interpreter boot slice with the placeholder MMIO region;
        // useful to see where the guest stalls before the hardware model is
        // complete.
        const u32 maxInstructions = argc >= 4 ? static_cast<u32>(std::strtoul(argv[3], nullptr, 10)) : 100000u;
        std::map<u32, u32> readCounts, writeCounts;
        bus.ioObserver = [&](u32 addr, u8, bool write) {
            auto& m = write ? writeCounts : readCounts;
            m[addr & 0xFFFF]++;
        };
        SnesCpuState cpu;
        snesCpuReset(cpu, bus);
        const SnesStepResult r = snesCpuRun(cpu, maxInstructions);
        std::printf("ROM:              %s\n", rom.fileName.c_str());
        std::printf("Result:           %s (%u instructions)\n", r.ok ? "ok" : r.error.c_str(), r.instructions);
        std::printf("State:            PBR:PC=$%02X:%04X P=$%02X E=%u S=$%04X D=$%04X DBR=$%02X\n",
                    cpu.pbr, cpu.pc, cpu.p, cpu.e, cpu.s, cpu.d, cpu.dbr);
        std::printf("                  A=$%04X X=$%04X Y=$%04X cycles=%u\n", cpu.a, cpu.x, cpu.y, cpu.cycles);
        std::printf("MMIO reads:  ");
        for (const auto& [addr, count] : readCounts) std::printf(" $%04X x%u", addr, count);
        std::printf("\nMMIO writes: ");
        int shown = 0;
        for (const auto& [addr, count] : writeCounts) {
            std::printf(" $%04X x%u", addr, count);
            if (++shown >= 40) { std::printf(" ..."); break; }
        }
        std::printf("\n");
        return r.ok ? 0 : 1;
    }

    if (cmd == "analyze") {
        const SnesAnalysisResult result = analyzeSnesRom(bus);
        std::printf("ROM:              %s\n", rom.fileName.c_str());
        std::printf("Reset vector:     $%04X (emulation mode entry at $00:%04X)\n",
                    rom.info.emulationResetVector, rom.info.emulationResetVector);
        std::printf("Instructions:     %u\n", result.instructions);
        std::printf("Block entries:    %u\n", result.blockEntries);
        std::printf("Code bytes:       %u\n", result.codeBytes);
        std::printf("Indirect sites:   %u\n", result.indirectSites);
        std::printf("Coverage:         %s\n", result.complete ? "COMPLETE" : "INCOMPLETE");
        for (const u32 addr : result.indirect) {
            std::printf("  indirect at $%02X:%04X\n", (addr >> 16) & 0xFF, addr & 0xFFFF);
        }
        const size_t maxIssues = 32;
        for (size_t i = 0; i < result.issues.size() && i < maxIssues; ++i) {
            const SnesAnalysisIssue& issue = result.issues[i];
            std::printf("  issue at $%02X:%04X: %s\n", (issue.address >> 16) & 0xFF,
                        issue.address & 0xFFFF, issue.message.c_str());
        }
        if (result.issues.size() > maxIssues)
            std::printf("  ... %zu more issue(s)\n", result.issues.size() - maxIssues);
        return result.complete ? 0 : 1;
    }

    if (cmd == "disasm") {
        u32 address = 0;
        if (argc >= 4) {
            if (!parseAddress(argv[3], address)) {
                std::fprintf(stderr, "snesretrotool: invalid address '%s'\n", argv[3]);
                return 2;
            }
        } else {
            address = rom.info.emulationResetVector;
        }
        u32 count = 32;
        if (argc >= 5) count = static_cast<u32>(std::strtoul(argv[4], nullptr, 10));
        u32 pc = address & 0xFFFF;
        u8 pbr = static_cast<u8>((address >> 16) & 0xFF);
        bool m16 = false;
        bool x16 = false;
        for (u32 i = 0; i < count; ++i) {
            const SnesDecodeOutcome dec = decodeSnesAt(bus, pbr, static_cast<u16>(pc), m16, x16);
            if (!dec.ok) {
                std::printf("%02X:%04X  <decode error: %s>\n", pbr, pc, dec.error.c_str());
                break;
            }
            const SnesInsn& insn = dec.insn;
            std::string bytes;
            char b[4][4];
            for (u8 k = 0; k < insn.length; ++k) {
                std::snprintf(b[k], sizeof b[k], "%02X ", bus.readRom((static_cast<u32>(pbr) << 16) | static_cast<u16>(pc + k)));
                bytes += b[k];
            }
            std::printf("%02X:%04X  %-12s %s\n", pbr, pc, bytes.c_str(),
                        snesDisassemble(insn, static_cast<u16>(pc)).c_str());
            if (insn.mnemonic == SnesMnemonic::Rep) {
                if (insn.operand & 0x20) m16 = true;
                if (insn.operand & 0x10) x16 = true;
            } else if (insn.mnemonic == SnesMnemonic::Sep) {
                if (insn.operand & 0x20) m16 = false;
                if (insn.operand & 0x10) x16 = false;
            }
            pc = static_cast<u16>(pc + insn.length);
        }
        return 0;
    }

    printUsage();
    return 2;
}
