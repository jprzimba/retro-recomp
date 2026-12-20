// Headless command line utility for ROM analysis and (later) boot diagnostics.
#include "core/megadrive/rom.h"
#include "core/megadrive/game_id.h"
#include "common/paths.h"
#include "common/log.h"
#include "core/megadrive/recompiler/m68k/analysis.h"
#include "core/megadrive/recompiler/m68k/disasm.h"
#include "core/megadrive/recompiler/ir/ir_builder.h"
#include "core/megadrive/recompiler/ir/optimizer.h"
#include "core/megadrive/recompiler/ir/ir_interp.h"
#include "core/megadrive/recompiler/x64/codegen.h"
#include "core/megadrive/recompiler/jit.h"
#include "core/megadrive/recompiler/recompiler.h"
#include "core/megadrive/recompiler/m68k/state.h"
#include "core/megadrive/hardware/memory/bus.h"
#include "core/megadrive/hardware/audio/ym2612.h"
#include "core/megadrive/hardware/audio/psg.h"
#include "core/megadrive/hardware/z80/z80.h"
#include "core/megadrive/runtime/machine.h"
#include "core/megadrive/runtime/game_mods.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <fstream>
#include <chrono>
#include <cstring>
#include <cmath>
#include <windows.h>
#include <vector>
#include <deque>
#include <set>
#include <unordered_map>
#include <algorithm>

using namespace RetroRecomp;

static void printStateDiff(const char* name, const M68KState& a, const M68KState& b) {
    std::printf("%s: pc %06X/%06X sr %04X/%04X flags N%u/%u Z%u/%u V%u/%u C%u/%u X%u/%u\n",
                name, a.pc, b.pc, getSR(a), getSR(b),
                a.flagN, b.flagN, a.flagZ, b.flagZ, a.flagV, b.flagV,
                a.flagC, b.flagC, a.flagX, b.flagX);
    for (int i = 0; i < 8; ++i)
        if (a.d[i] != b.d[i]) std::printf("  D%d %08X / %08X\n", i, a.d[i], b.d[i]);
    for (int i = 0; i < 8; ++i)
        if (a.a[i] != b.a[i]) std::printf("  A%d %08X / %08X\n", i, a.a[i], b.a[i]);
}

static int runDiffGuarded(M68KState* ja, Jit* jit, M68KState* ib, const Rom* rom, int blocks) {
    for (int i = 0; i < blocks; ++i) {
        if (ja->pc != ib->pc) {
            std::printf("PC divergence at block %d: jit=%06X interp=%06X\n", i, ja->pc, ib->pc);
            printStateDiff("state", *ja, *ib);
            return 4;
        }
        u32 pc = ja->pc;
        auto built = ir::buildBlock(rom->data.data(), rom->data.size(), pc);
        if (!built.ok) {
            std::printf("build failed at %06X: %s\n", pc, built.error.c_str());
            return 5;
        }
        ir::optimize(built.block);
        CompiledBlock* blk = jit->get(pc);
        if (!blk) { std::printf("jit compile failed at %06X\n", pc); return 6; }
        blk->fn()(ja);
        ir::executeBlock(*ib, built.block);
        if (ja->pc != ib->pc || ja->d[0] != ib->d[0] || ja->d[1] != ib->d[1] ||
            ja->d[2] != ib->d[2] || ja->d[3] != ib->d[3] || ja->d[4] != ib->d[4] ||
            ja->d[5] != ib->d[5] || ja->d[6] != ib->d[6] || ja->d[7] != ib->d[7] ||
            ja->a[0] != ib->a[0] || ja->a[1] != ib->a[1] || ja->a[2] != ib->a[2] ||
            ja->a[3] != ib->a[3] || ja->a[4] != ib->a[4] || ja->a[5] != ib->a[5] ||
            ja->a[6] != ib->a[6] || ja->a[7] != ib->a[7] ||
            ja->flagN != ib->flagN || ja->flagZ != ib->flagZ || ja->flagV != ib->flagV ||
            ja->flagC != ib->flagC || ja->flagX != ib->flagX) {
            std::printf("divergence after block %d at $%06X (next jit=$%06X interp=$%06X)\n",
                        i, pc, ja->pc, ib->pc);
            std::printf("%s", ir::dump(built.block).c_str());
            printStateDiff("state", *ja, *ib);
            return 8;
        }
        if (i % 1000 == 0) std::printf("[%6d] pc=$%06X\n", i, ja->pc);
    }
    std::printf("no divergence in %d blocks, final pc=$%06X\n", blocks, ja->pc);
    return 0;
}

static std::string defaultRomPath() {
#ifdef RETRO_PROJECT_ROOT
    std::string p = joinPath(RETRO_PROJECT_ROOT, "Shinobi III.bin");
    std::ifstream f(toWide(p), std::ios::binary);
    if (f) return p;
#endif
    std::string root = findProjectRoot();
    if (!root.empty()) return joinPath(root, "Shinobi III.bin");
    return "Shinobi III.bin";
}

// Diagnostic in-memory ROM patch list, e.g. "0xB67E=0x4E71,0x221A0=0x4E75".
static void applyRomPatches(Machine& m, const char* spec) {
    if (!spec) return;
    const std::string text = spec;
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t comma = text.find(',', pos);
        const std::string token = text.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        const size_t eq = token.find('=');
        if (eq != std::string::npos) {
            const unsigned long addr = std::strtoul(token.substr(0, eq).c_str(), nullptr, 0);
            const unsigned long value = std::strtoul(token.substr(eq + 1).c_str(), nullptr, 0);
            if (addr + 1 < m.rom().data.size()) {
                m.rom().data[addr] = static_cast<u8>(value >> 8);
                m.rom().data[addr + 1] = static_cast<u8>(value);
            }
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
}

// Battery SRAM persistence for headless runs: MD_SRAM=<path> loads the
// .srm file after machine start and saves it back at the end when dirty.
static void loadSramEnv(Bus& bus) {
    if (const char* e = std::getenv("MD_SRAM")) bus.loadSramFile(e);
}
static void saveSramEnv(Bus& bus) {
    const char* e = std::getenv("MD_SRAM");
    if (e && bus.sramDirty()) bus.saveSramFile(e);
}

// Six-button pad protocol for both ports (the launcher enables it from
// settings; headless runs need the opt-in to exercise X/Y/Z/Mode).
static void applySixButtonEnv(Machine& m) {
    if (const char* e = std::getenv("MD_SIX_BUTTON")) {
        const bool on = std::atoi(e) != 0;
        m.bus().controllers().setSixButton(0, on);
        m.bus().controllers().setSixButton(1, on);
    }
}

struct ScriptEvent {
    int frame, duration;
    u16 mask;
};

// Input movie written by the game host: "MDMV" + version byte, then one
// little-endian {u16 port1, u16 port2} record per emulated frame.
struct InputMovie {
    std::vector<u16> port1;
    std::vector<u16> port2;
    bool load(const char* path) {
        std::ifstream f(toWide(path), std::ios::binary);
        if (!f) return false;
        char magic[4]{};
        f.read(magic, 4);
        if (std::memcmp(magic, "MDMV", 4) != 0) return false;
        char version = 0;
        f.read(&version, 1);
        if (version != 1) return false;
        u8 rec[4];
        while (f.read(reinterpret_cast<char*>(rec), sizeof rec)) {
            port1.push_back(static_cast<u16>(rec[0] | (rec[1] << 8)));
            port2.push_back(static_cast<u16>(rec[2] | (rec[3] << 8)));
        }
        return true;
    }
};

// Input script syntax: "frame:mask:duration,frame:mask:duration,...".
static std::vector<ScriptEvent> parseInputScript(const char* env) {
    std::vector<ScriptEvent> out;
    if (!env) return out;
    const std::string spec = env;
    size_t pos = 0;
    while (pos <= spec.size()) {
        const size_t comma = spec.find(',', pos);
        const std::string token = spec.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        int frame = 0, duration = 1;
        unsigned mask = 0;
        if (std::sscanf(token.c_str(), "%d:%i:%d", &frame, &mask, &duration) == 3)
            out.push_back({frame, duration, static_cast<u16>(mask)});
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}

static void usage() {
    std::printf(
        "retrotool - Retro Recomp developer tool\n"
        "Usage:\n"
        "  retrotool info [rom]\n"
        "  retrotool analyze [rom] [--report file]\n"
        "  retrotool disasm [rom] <start-hex> <count>\n"
        "  retrotool recompile [rom]\n"
        "  retrotool ir [rom] <start-hex>\n"
        "  retrotool steps [rom] <count>\n"
        "  retrotool irrun [rom] <start-hex>\n"
        "  retrotool code [rom] <start-hex>\n"
        "  retrotool interp [rom] <blocks>\n"
        "  retrotool diff [rom] <blocks>\n"
        "  retrotool diffboot [rom] <frames>\n"
        "  retrotool blockdiff [rom] <frame>\n"
        "  retrotool boot [rom] [frames] [screenshot.ppm]\n"
        "  retrotool trace [rom] [frames]\n"
        "  retrotool scan [rom] [frames] [out.txt]\n"
        "  retrotool vrampng [rom] [frames] [out.ppm]\n");
}

// POD-only helper so MSVC permits SEH around the native block calls.
static int runStepsGuarded(M68KState* state, Jit* jit, int count, Bus* bus = nullptr) {
    __try {
        for (int i = 0; i < count; ++i) {
            u32 pc = state->pc;
            CompiledBlock* blk = jit->get(pc);
            if (!blk) {
                std::printf("compile failed at $%06X: %s\n", pc, jit->lastError().c_str());
                break;
            }
            if (pc == 0x4B4 && bus) {
                std::printf("before BSET: val=%02X Z=%u NEcond=%d\n",
                            bus->read8(0xA11100), state->flagZ,
                            m68k_test_condition(state, 6));
            }
            blk->fn()(state);
            if (pc == 0x4B4 && bus) {
                std::printf("after  BSET: val=%02X Z=%u NEcond=%d pc=%06X\n",
                            bus->read8(0xA11100), state->flagZ,
                            m68k_test_condition(state, 6), state->pc);
            }
            if (i < 40 || i % 100 == 0) {
                std::printf("[%4d] $%06X -> $%06X D0=%08X D7=%08X A7=%08X SR=%04X\n", i, pc, state->pc,
                            state->d[0], state->d[7], state->a[7], getSR(*state));
            }
            if (state->stopped) { std::printf("CPU stopped\n"); break; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::printf("EXCEPTION 0x%08lX pc=$%06X A0=$%08X A7=$%08X\n",
                    GetExceptionCode(), state->pc, state->a[0], state->a[7]);
        return 9;
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 1; }
    std::string cmd = argv[1];
    std::string romPath = argc >= 3 ? argv[2] : defaultRomPath();

    if (cmd == "disasm") {
        Rom rom;
        if (!rom.load(romPath)) { std::fprintf(stderr, "cannot load ROM: %s\n", romPath.c_str()); return 2; }
        u32 start = argc >= 4 ? static_cast<u32>(std::strtoul(argv[3], nullptr, 16)) : rom.read32(4);
        int count = argc >= 5 ? std::atoi(argv[4]) : 32;
        u32 pc = start;
        for (int i = 0; i < count && pc + 2 <= rom.size(); ++i) {
            u8 len = 2;
            std::string text = m68k::disassemble(rom.data.data(), rom.data.size(), pc, &len);
            std::printf("%06X: %-32s", pc, text.c_str());
            std::printf("  ;");
            for (u8 k = 0; k < len && pc + k < rom.size(); ++k) std::printf(" %02X", rom.data[pc + k]);
            std::printf("\n");
            pc += len;
        }
        return 0;
    }

    Rom rom;
    if (!rom.load(romPath)) {
        std::fprintf(stderr, "cannot load ROM: %s\n", romPath.c_str());
        return 2;
    }
    std::printf("ROM: %s (%u bytes)\nSHA-256: %s\n", rom.fileName.c_str(), rom.size(), rom.sha256.c_str());
    if (!rom.header.valid)
        std::printf("WARNING: %s\n", rom.header.validationMessage.c_str());
    std::printf("System: %s\nDomestic: %s\nInternational: %s\nSerial: %s\nRegion: %s\n",
                rom.header.systemName.c_str(), rom.header.domesticName.c_str(),
                rom.header.internationalName.c_str(), rom.header.serial.c_str(), rom.header.region.c_str());
    std::printf("Header checksum: %04X  Computed: %04X\n", rom.header.checksum, rom.checksumComputed);

    if (cmd == "analyze") {
        auto r = m68k::analyzeRom(rom);
        std::printf("\n%s", r.reportText.c_str());
        std::string reportPath = joinPath(findProjectRoot(), "build/analysis_report.txt");
        if (argc >= 5 && std::string(argv[3]) == "--report") reportPath = argv[4];
        std::ofstream out(toWide(reportPath), std::ios::binary);
        if (out) { out << r.reportText; std::printf("\nReport written to %s\n", reportPath.c_str()); }
        return r.ok ? 0 : 3;
    }
    if (cmd == "recompile") {
        // Headless version of the launcher's Convert step: analyze, generate
        // native code for every discovered block and save the cache.
        std::fprintf(stderr, "recompile: start\n");
        std::fflush(stderr);
        const std::string cacheDir = joinPath(findProjectRoot(), "build/recompile_cache");
        std::fprintf(stderr, "recompile: cacheDir=%s\n", cacheDir.c_str());
        std::fflush(stderr);
        RecompileReport r = recompileRom(rom, cacheDir, [](const std::string& stage, int pct, const std::string& detail) {
            std::printf("[%3d%%] %-28s %s\n", pct, stage.c_str(), detail.c_str());
            std::fflush(stdout);
        });
        std::printf("\n%s", r.log.c_str());
        if (!r.ok) {
            std::fprintf(stderr, "recompile failed: %s\n", r.error.c_str());
            return 1;
        }
        std::printf("recompile ok: %u blocks, %llu native bytes, cache %s\n",
                    r.cacheEntries, static_cast<unsigned long long>(r.nativeCodeBytes),
                    r.cachePath.c_str());
        return 0;
    }
    if (cmd == "ir") {
        u32 start = argc >= 4 ? static_cast<u32>(std::strtoul(argv[3], nullptr, 16)) : rom.read32(4);
        auto b = ir::buildBlock(rom.data.data(), rom.data.size(), start);
        if (!b.ok) { std::fprintf(stderr, "build failed: %s\n", b.error.c_str()); return 2; }
        auto stats = ir::optimize(b.block);
        std::printf("block $%06X fallthrough $%06X cycles %u guest bytes %u\n%s",
                    b.block.start, b.block.fallthrough, b.block.cycles, b.block.guestBytes,
                    ir::dump(b.block).c_str());
        std::printf("optimizer: nops=%u flags=%u moves=%u constants=%u\n",
                    stats.nopsRemoved, stats.flagsRemoved, stats.movesFolded, stats.constantsFolded);
        return 0;
    }
    if (cmd == "steps") {
        Bus bus;
        bus.init(&rom);
        M68KState state{};
        state.bus = &bus;
        state.pc = rom.read32(4);
        state.a[7] = rom.read32(0);
        state.sr = 0x2700;
        state.flagZ = 1;
        Jit jit;
        jit.init(&rom, &state);
        int count = argc >= 4 ? std::atoi(argv[3]) : 100;
        int rc = runStepsGuarded(&state, &jit, count, &bus);
        if (rc) return rc;
        std::printf("blocks=%llu x64=%llu bytes ir=%llu\n",
                    (unsigned long long)jit.stats().blocksCompiled,
                    (unsigned long long)jit.stats().x64Bytes,
                    (unsigned long long)jit.stats().irInstructions);
        return 0;
    }
    if (cmd == "code") {
        u32 start = argc >= 4 ? static_cast<u32>(std::strtoul(argv[3], nullptr, 16)) : rom.read32(4);
        auto b = ir::buildBlock(rom.data.data(), rom.data.size(), start);
        if (!b.ok) { std::fprintf(stderr, "build failed: %s\n", b.error.c_str()); return 2; }
        ir::optimize(b.block);
        auto g = x64::generate(b.block);
        std::printf("code for $%06X (%zu bytes):\n", start, g.code.size());
        for (size_t i = 0; i < g.code.size(); ++i) {
            std::printf("%02X ", g.code[i]);
            if ((i & 15) == 15) std::printf("\n");
        }
        std::printf("\n%s", ir::dump(b.block).c_str());
        return 0;
    }
    if (cmd == "diff") {
        Bus busA, busB;
        busA.init(&rom);
        busB.init(&rom);
        M68KState ja{}, ib{};
        ja.bus = &busA;
        ib.bus = &busB;
        ja.pc = ib.pc = rom.read32(4);
        ja.a[7] = ib.a[7] = rom.read32(0);
        ja.sr = ib.sr = 0x2700;
        ja.flagZ = ib.flagZ = 1;
        Jit jit;
        jit.init(&rom, &ja);
        int blocks = argc >= 4 ? std::atoi(argv[3]) : 5000;
        return runDiffGuarded(&ja, &jit, &ib, &rom, blocks);
    }
    if (cmd == "interp") {
        Bus bus;
        bus.init(&rom);
        M68KState state{};
        state.bus = &bus;
        state.pc = rom.read32(4);
        state.a[7] = rom.read32(0);
        state.sr = 0x2700;
        state.flagZ = 1;
        int count = argc >= 4 ? std::atoi(argv[3]) : 10000;
        for (int i = 0; i < count; ++i) {
            auto b = ir::buildBlock(rom.data.data(), rom.data.size(), state.pc);
            if (!b.ok) { std::printf("build fail at $%06X: %s\n", state.pc, b.error.c_str()); return 3; }
            ir::optimize(b.block);
            ir::executeBlock(state, b.block);
            if (state.exc) {
                std::printf("exception %u at pc=$%06X\n", state.exc, state.pc);
                state.exc = 0;
            }
            if (i % 1000 == 0 || state.pc == 0x6E22) {
                std::printf("[%6d] pc=$%06X A0=%08X A1=%08X A7=%08X D0=%08X\n", i, state.pc,
                            state.a[0], state.a[1], state.a[7], state.d[0]);
            }
            if (state.pc == 0x6E22) { std::printf("reached 0x6E22\n"); break; }
        }
        return 0;
    }
    if (cmd == "irrun") {
        u32 start = argc >= 4 ? static_cast<u32>(std::strtoul(argv[3], nullptr, 16)) : rom.read32(4);
        auto b = ir::buildBlock(rom.data.data(), rom.data.size(), start);
        if (!b.ok) { std::fprintf(stderr, "build failed: %s\n", b.error.c_str()); return 2; }
        ir::optimize(b.block);
        Bus bus;
        bus.init(&rom);
        M68KState state{};
        state.bus = &bus;
        state.a[7] = 0xFFFFFE;
        // Set up D0=0, A0=0xFF0000, D1=1 for the clear-loop experiments.
        state.d[0] = 0;
        state.a[0] = 0xFF0000;
        state.d[1] = 1;
        state.pc = start;
        ir::executeBlock(state, b.block);
        std::printf("irrun $%06X -> pc=$%06X D0=%08X D1=%08X A0=%08X ram[0]=%02X\n",
                    start, state.pc, state.d[0], state.d[1], state.a[0], bus.read8(0xFF0000));
        return 0;
    }
    if (cmd == "blockdiff") {
        struct Snap {
            u32 pc; u32 d[8]; u32 a[8]; u16 sr; u8 n,z,v,c,x; u64 ramHash;
        };
        auto a = std::make_unique<Machine>();
        auto b = std::make_unique<Machine>();
        std::string err;
        if (!a->loadRom(romPath, err) || !b->loadRom(romPath, err)) return 2;
        b->setInterpreted(true);
        if (!a->start(err) || !b->start(err)) return 2;
        int frame = argc >= 4 ? std::atoi(argv[3]) : 12;
        // Optional scripted run comparable with `boot`: MD_INPUT_SCRIPT and
        // MD_BLOCKDIFF_END compare every frame from `frame` through END-1
        // (default: only the single frame `frame`).
        auto inputScript = parseInputScript(std::getenv("MD_INPUT_SCRIPT"));
        int endFrame = frame + 1;
        if (const char* e = std::getenv("MD_BLOCKDIFF_END")) endFrame = std::atoi(e);
        const bool frameDiff = std::getenv("MD_FRAMEDIFF") != nullptr;
        bool comparing = false;
        const bool checkRam = std::getenv("MD_BLOCKDIFF_RAM") != nullptr;
        std::vector<Snap> ta, tb;
        auto snap = [checkRam](M68KState& s) {
            Snap q{};
            q.pc = s.pc; q.sr = getSR(s);
            std::memcpy(q.d, s.d, sizeof(q.d)); std::memcpy(q.a, s.a, sizeof(q.a));
            q.n = s.flagN; q.z = s.flagZ; q.v = s.flagV; q.c = s.flagC; q.x = s.flagX;
            if (checkRam && s.bus) {
                const u8* ram = s.bus->ram();
                u64 h = 1469598103934665603ull;
                for (u32 i = 0; i < 0x10000; ++i) {
                    h ^= ram[i];
                    h *= 1099511628211ull;
                }
                q.ramHash = h;
            }
            return q;
        };
        a->setBlockObserver([&](M68KState& s) { if (comparing && !frameDiff) ta.push_back(snap(s)); });
        b->setBlockObserver([&](M68KState& s) { if (comparing && !frameDiff) tb.push_back(snap(s)); });
        for (int f = 0; f < endFrame; ++f) {
            InputState in;
            for (const auto& ev : inputScript) {
                if (f >= ev.frame && f < ev.frame + ev.duration) in.port1 |= ev.mask;
            }
            ta.clear(); tb.clear();
            comparing = f >= frame;
            a->runFrame(in); b->runFrame(in);
            if (!comparing) continue;
            if (frameDiff) {
                Snap sa = snap(a->cpu()), sb = snap(b->cpu());
                bool cpuDiff = sa.pc != sb.pc || sa.sr != sb.sr ||
                    std::memcmp(sa.d, sb.d, sizeof(sa.d)) || std::memcmp(sa.a, sb.a, sizeof(sa.a)) ||
                    sa.n != sb.n || sa.z != sb.z || sa.v != sb.v || sa.c != sb.c || sa.x != sb.x;
                bool ramDiff = std::memcmp(a->bus().ram(), b->bus().ram(), 0x10000) != 0;
                if (cpuDiff || ramDiff) {
                    std::printf("frame divergence at frame %d (cpu=%d ram=%d)\n", f, cpuDiff ? 1 : 0, ramDiff ? 1 : 0);
                    std::printf("JIT pc=%06X sr=%04X D=%08X %08X %08X %08X A=%08X %08X %08X %08X flags=%u%u%u%u%u\n",
                                sa.pc, sa.sr, sa.d[0], sa.d[1], sa.d[2], sa.d[3], sa.a[0], sa.a[1], sa.a[2], sa.a[3], sa.n,sa.z,sa.v,sa.c,sa.x);
                    std::printf("INT pc=%06X sr=%04X D=%08X %08X %08X %08X A=%08X %08X %08X %08X flags=%u%u%u%u%u\n",
                                sb.pc, sb.sr, sb.d[0], sb.d[1], sb.d[2], sb.d[3], sb.a[0], sb.a[1], sb.a[2], sb.a[3], sb.n,sb.z,sb.v,sb.c,sb.x);
                    int shown = 0;
                    for (u32 i = 0; i < 0x10000 && shown < 32; ++i) {
                        if (a->bus().ram()[i] != b->bus().ram()[i]) {
                            std::printf("  RAM[%04X] %02X / %02X\n", i, a->bus().ram()[i], b->bus().ram()[i]);
                            ++shown;
                        }
                    }
                    return 8;
                }
                continue;
            }
            size_t n = std::min(ta.size(), tb.size());
            bool frameDiverged = ta.size() != tb.size();
            size_t idx = n;
            for (size_t i = 0; i < n; ++i) {
                const auto& x = ta[i]; const auto& y = tb[i];
                if (x.pc != y.pc || x.sr != y.sr || std::memcmp(x.d, y.d, sizeof(x.d)) ||
                    std::memcmp(x.a, y.a, sizeof(x.a)) || x.n != y.n || x.z != y.z ||
                    x.v != y.v || x.c != y.c || x.x != y.x ||
                    (checkRam && x.ramHash != y.ramHash)) {
                    frameDiverged = true; idx = i; break;
                }
            }
            if (!frameDiverged) {
                if (endFrame - frame == 1)
                    std::printf("block traces identical for frame %d (pc=$%06X)\n", frame, a->cpu().pc);
                continue;
            }
            std::printf("block divergence at frame %d index %zu (jit blocks=%zu interp blocks=%zu)\n",
                        f, idx, ta.size(), tb.size());
            if (idx < n) {
                const auto& x = ta[idx]; const auto& y = tb[idx];
                std::printf("JIT  pc=%06X sr=%04X D=%08X %08X %08X %08X A=%08X %08X %08X %08X flags=%u%u%u%u%u\n",
                            x.pc, x.sr, x.d[0], x.d[1], x.d[2], x.d[3], x.a[0], x.a[1], x.a[2], x.a[3], x.n,x.z,x.v,x.c,x.x);
                std::printf("INT  pc=%06X sr=%04X D=%08X %08X %08X %08X A=%08X %08X %08X %08X flags=%u%u%u%u%u\n",
                            y.pc, y.sr, y.d[0], y.d[1], y.d[2], y.d[3], y.a[0], y.a[1], y.a[2], y.a[3], y.n,y.z,y.v,y.c,y.x);
                if (idx > 0) {
                    std::printf("previous JIT pc=%06X sr=%04X INT pc=%06X sr=%04X\n", ta[idx-1].pc, ta[idx-1].sr, tb[idx-1].pc, tb[idx-1].sr);
                }
                if (idx > 1) {
                    std::printf("prior    JIT pc=%06X sr=%04X INT pc=%06X sr=%04X\n", ta[idx-2].pc, ta[idx-2].sr, tb[idx-2].pc, tb[idx-2].sr);
                }
                if (checkRam) {
                    std::printf("RAM hash JIT=%016llX INT=%016llX\n",
                                static_cast<unsigned long long>(x.ramHash),
                                static_cast<unsigned long long>(y.ramHash));
                }
            }
            return 9;
        }
        std::printf("block traces identical for frames %d..%d (pc=$%06X)\n", frame, endFrame - 1, a->cpu().pc);
        return 0;
    }
    if (cmd == "diffboot") {
        auto a = std::make_unique<Machine>();
        auto b = std::make_unique<Machine>();
        std::string err;
        if (!a->loadRom(romPath, err) || !b->loadRom(romPath, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        a->setInterpreted(false);
        b->setInterpreted(true);
        if (!a->start(err) || !b->start(err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        int frames = argc >= 4 ? std::atoi(argv[3]) : 300;
        InputState in;
        for (int f = 0; f < frames; ++f) {
            a->runFrame(in);
            b->runFrame(in);
            bool diff = a->cpu().pc != b->cpu().pc ||
                        getSR(a->cpu()) != getSR(b->cpu()) ||
                        a->cpu().flagN != b->cpu().flagN || a->cpu().flagZ != b->cpu().flagZ ||
                        a->cpu().flagV != b->cpu().flagV || a->cpu().flagC != b->cpu().flagC ||
                        a->cpu().flagX != b->cpu().flagX ||
                        std::memcmp(a->cpu().d, b->cpu().d, sizeof(a->cpu().d)) != 0 ||
                        std::memcmp(a->cpu().a, b->cpu().a, sizeof(a->cpu().a)) != 0 ||
                        std::memcmp(a->bus().ram(), b->bus().ram(), 0x10000) != 0;
            if (diff) {
                std::printf("diffboot divergence at frame %d\n", f);
                printStateDiff("state", a->cpu(), b->cpu());
                for (u32 i = 0; i < 0x10000; ++i) {
                    if (a->bus().ram()[i] != b->bus().ram()[i]) {
                        std::printf("  RAM[%04X] %02X / %02X\n", i, a->bus().ram()[i], b->bus().ram()[i]);
                        if (i > 0x100) break;
                    }
                }
                std::printf("vdp regs JIT:"); for (int i = 0; i < 24; ++i) std::printf(" %02X", a->bus().vdp().registers()[i]); std::printf("\n");
                std::printf("vdp regs INT:"); for (int i = 0; i < 24; ++i) std::printf(" %02X", b->bus().vdp().registers()[i]); std::printf("\n");
                return 8;
            }
            if (f % 50 == 0) std::printf("frame %d pc=$%06X\n", f, a->cpu().pc);
        }
        std::printf("diffboot: no divergence in %d frames, final pc=$%06X\n", frames, a->cpu().pc);
        return 0;
    }
    if (cmd == "trace") {
        Log::instance().setFile(joinPath(findProjectRoot(), "build/retrotool.log"));
        auto m = std::make_unique<Machine>();
        std::string err;
        if (!m->loadRom(romPath, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        if (!m->start(err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        int frames = argc >= 4 ? std::atoi(argv[3]) : 600;
        struct Ev { u32 pc, a7, d0; u16 sr; };
        std::deque<Ev> ring;
        bool faulted = false;
        bool seen = false;
        u64 blocks = 0;
        u32 lastTick = 0;
        bool dumped = false;
        m->setBlockObserver([&](M68KState& s) {
            ++blocks;
            if (std::getenv("MD_MAP")) {
                static u32 lastPc = 0;
                static int shown = 0;
                if (s.pc == 0x6CBC && shown < 6) {
                    ++shown;
                    std::printf("NT prev=$%06X a0=$%06X d6=%08X bytes:", lastPc, s.a[0], s.d[6]);
                    for (int i = 0; i < 32; ++i) std::printf(" %02X", m->bus().read8(s.a[0] + i));
                    std::printf("\n");
                    std::fflush(stdout);
                }
                lastPc = s.pc;
            }
            if (std::getenv("MD_DCHK")) {
                static bool active = false;
                static u32 ea0 = 0, ea1 = 0;
                static int idx = 0;
                if (s.pc == 0x3F8A) {
                    active = true;
                    ea0 = s.a[0];
                    ea1 = s.a[1];
                } else if (active && (s.pc < 0x3F8A || s.pc > 0x3FE0)) {
                    active = false;
                    char name[64];
                    std::snprintf(name, sizeof name, "build/dchk_%d.bin", idx);
                    std::ofstream f(name, std::ios::binary);
                    if (f) f.write(reinterpret_cast<const char*>(m->bus().ram() + (ea1 & 0xFFFF)), 0x1000);
                    const u16 hdr = static_cast<u16>((m->bus().read8(ea0) << 8) | m->bus().read8(ea0 + 1));
                    std::printf("DCHK%d a0=$%06X a1=$%06X hdr=$%04X -> %s endA1=$%06X len=%u\n", idx, ea0, ea1, hdr, name, s.a[1], (s.a[1] - ea1) & 0xFFFFFF);
                    ++idx;
                }
            }
            if (std::getenv("MD_DECOMP_TRACE")) {
                static int entries = 0;
                if (s.pc == 0x3FE2 && entries < 12) {
                    ++entries;
                    std::printf("DECOMP entry a0=$%06X a1=$%06X\n", s.a[0], s.a[1]);
                    if (entries == 3) {
                        std::ofstream f("build/chunk1_emu.bin", std::ios::binary);
                        if (f) f.write(reinterpret_cast<const char*>(m->bus().ram() + 0x7714), 0x2000);
                    }
                }
                static u32 prev0 = 0, prev1 = 0;
                static int shown = 0;
                const u32 v0 = m->bus().ram()[0x7714];
                const u32 v1 = m->bus().ram()[0x7804];
                if ((v0 != prev0 || v1 != prev1) && shown < 24) {
                    prev0 = v0; prev1 = v1;
                    ++shown;
                    std::printf("RAM7714 change pc=$%06X a0=$%06X a1=$%06X bytes:", s.pc, s.a[0], s.a[1]);
                    for (int i = 0x7714; i < 0x7724; ++i) std::printf(" %02X", m->bus().ram()[i]);
                    std::printf("\n");
                    std::fflush(stdout);
                }
            }
            if (!dumped && (s.pc == 0x6E22 || s.pc == 0x470E)) {
                const u16 off = (s.pc == 0x6E22) ? 0x9C10 : 0x7710;
                const char* name = (s.pc == 0x6E22) ? "build/decomp_emu_6e.bin" : "build/decomp_emu_47.bin";
                std::ofstream f(name, std::ios::binary);
                if (f) f.write(reinterpret_cast<const char*>(m->bus().ram() + off), 0x800);
                std::printf("dumped decompressor output at pc=$%06X to %s (a0=$%06X)\n", s.pc, name, s.a[0]);
                dumped = true;
            }
            if (std::getenv("MD_DECOMP_TRACE") && s.pc >= 0x3FE2 && s.pc <= 0x4090) {
                std::printf("E %06X %08X %08X %08X %08X %08X %08X %08X %06X %06X %06X %d%d%d%d%d\n",
                            s.pc, s.d[0], s.d[1], s.d[2], s.d[3], s.d[4], s.d[5], s.d[6],
                            s.a[0], s.a[1], s.a[7],
                            s.flagX, s.flagZ, s.flagN, s.flagV, s.flagC);
            }
            Ev e{ s.pc, s.a[7], s.d[0], getSR(s) };
            ring.push_back(e);
            if (ring.size() > 120) ring.pop_front();
            if (s.pc != 0x32E) seen = true;
            const u32 tick = m->bus().read16(0xFF0022);
            const bool restarted = seen && blocks > 2000000 &&
                (s.pc == 0x41A || s.pc == 0x44C || s.pc == 0x452 || s.pc == 0x454 ||
                 s.pc == 0x458 || s.pc == 0x464 || s.pc == 0x46A || s.pc == 0x490);
            if (!faulted && restarted) {
                faulted = true;
                std::printf("--- reboot entry reached at block %llu, A7=%08X SR=%04X D0=%08X\n",
                            (unsigned long long)blocks, e.a7, e.sr, e.d0);
                for (size_t i = 0; i < ring.size(); ++i) {
                    const Ev& q = ring[i];
                    std::printf("%3zu pc=$%06X A7=%08X D0=%08X SR=%04X\n",
                                i, q.pc, q.a7, q.d0, q.sr);
                }
                std::fflush(stdout);
            }
            if (tick > lastTick) lastTick = tick;
        });
        std::printf("trace start pc=$%06X A7=%08X SR=%04X\n", m->cpu().pc, m->cpu().a[7], (unsigned)getSR(m->cpu()));
        InputState in;
        for (int i = 0; i < frames; ++i) m->runFrame(in);
        std::printf("trace done frames=%d blocks=%llu faulted=%d final pc=$%06X A7=%08X\n",
                    frames, (unsigned long long)blocks, faulted ? 1 : 0, m->cpu().pc, m->cpu().a[7]);
        return 0;
    }
    if (cmd == "scan") {
        auto m = std::make_unique<Machine>();
        std::string err;
        if (!m->loadRom(romPath, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        if (!m->start(err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        int frames = argc >= 4 ? std::atoi(argv[3]) : 3000;
        InputState in;
        for (int i = 0; i < frames; ++i) m->runFrame(in);
        std::set<u32> pcs;
        for (auto& entry : m->jit().blocks()) {
            const CompiledBlock& blk = *entry.second;
            u32 pc = blk.start;
            const u32 end = blk.start + (blk.guestBytes ? blk.guestBytes : 2);
            while (pc < end) {
                u8 len = 2;
                (void)m68k::disassemble(rom.data.data(), rom.data.size(), pc, &len);
                pcs.insert(pc);
                if (len == 0) break;
                pc += len;
            }
        }
        std::string outPath = argc >= 5 ? argv[4] : joinPath(findProjectRoot(), "build/scan.txt");
        std::ofstream out(toWide(outPath), std::ios::binary);
        if (!out) { std::fprintf(stderr, "cannot write %s\n", outPath.c_str()); return 2; }
        for (u32 pc : pcs) {
            u8 len = 2;
            std::string text = m68k::disassemble(rom.data.data(), rom.data.size(), pc, &len);
            out << std::hex << pc << std::dec << ' ' << static_cast<unsigned>(len) << ' ' << text << '\n';
        }
        std::printf("scan: %zu instruction sites written to %s\n", pcs.size(), outPath.c_str());
        return 0;
    }
    if (cmd == "vrampng") {
        auto m = std::make_unique<Machine>();
        std::string err;
        if (!m->loadRom(romPath, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        if (!m->start(err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        int frames = argc >= 4 ? std::atoi(argv[3]) : 3000;
        InputState in;
        for (int i = 0; i < frames; ++i) m->runFrame(in);
        const int cols = 64, rows = 32;
        const int w = cols * 8, h = rows * 8;
        std::vector<u8> img(static_cast<size_t>(w) * h, 0);
        for (int t = 0; t < cols * rows; ++t) {
            for (int y = 0; y < 8; ++y) {
                for (int x = 0; x < 8; ++x) {
                    u32 addr = (static_cast<u32>(t) * 32 + y * 4 + (x >> 1)) & 0xFFFF;
                    u8 b = m->bus().vdp().peekVram(addr);
                    u8 pix = (x & 1) ? (b & 0x0F) : (b >> 4);
                    img[static_cast<size_t>(t / cols * 8 + y) * w + (t % cols) * 8 + x] =
                        static_cast<u8>(pix * 17);
                }
            }
        }
        std::string outPath = argc >= 5 ? argv[4] : joinPath(findProjectRoot(), "build/vram.ppm");
        std::ofstream out(toWide(outPath), std::ios::binary);
        if (!out) { std::fprintf(stderr, "cannot write %s\n", outPath.c_str()); return 2; }
        out << "P5\n" << w << " " << h << "\n255\n";
        out.write(reinterpret_cast<const char*>(img.data()), static_cast<std::streamsize>(img.size()));
        std::printf("vrampng: %s (%dx%d) at frame %d\n", outPath.c_str(), w, h, frames);
        return 0;
    }
    if (cmd == "dumpmem") {
        auto m = std::make_unique<Machine>();
        std::string err;
        if (!m->loadRom(romPath, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        if (const char* e = std::getenv("MD_PATCH")) applyRomPatches(*m, e);
        if (!m->start(err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        loadSramEnv(m->bus());
        applySixButtonEnv(*m);
        int frames = argc >= 4 ? std::atoi(argv[3]) : 3000;
        InputState in;
        if (std::getenv("MD_START")) in.port1 = 0x0080;
        int startFrame = -1, downFrame = -1, start2Frame = -1;
        if (const char* e = std::getenv("MD_START_FRAME")) startFrame = std::atoi(e);
        if (const char* e = std::getenv("MD_DOWN_FRAME")) downFrame = std::atoi(e);
        if (const char* e = std::getenv("MD_START2_FRAME")) start2Frame = std::atoi(e);
        auto inputScript = parseInputScript(std::getenv("MD_INPUT_SCRIPT"));
        auto inputScript2 = parseInputScript(std::getenv("MD_INPUT2_SCRIPT"));
        if (std::getenv("MD_MOD_EXTRAS")) {
            ExtrasMenu menu;
            menu.itemCount = [] { return 3; };
            menu.item = [](int i) {
                static const char* labels[] = {"MASTER VOLUME", "MUSIC VOLUME", "SFX VOLUME"};
                static const char* values[] = {"60", "100", "100"};
                return ExtrasMenuItem{labels[i], values[i]};
            };
            menu.adjust = [](int, int) {};
            if (identifyGame(m->rom().sha256) == GameId::GoldenAxe2)
                installGa2ExtrasMod(*m, std::move(menu));
            else if (identifyGame(m->rom().sha256) == GameId::GoldenAxe)
                installGa1ExtrasMod(*m, std::move(menu));
            else if (identifyGame(m->rom().sha256) == GameId::GoldenAxe3)
                installGa3ExtrasMod(*m, std::move(menu));
            else if (identifyGame(m->rom().sha256) == GameId::ThreeNinjasKickBack)
                installNinjaExtrasMod(*m, std::move(menu));
            else if (identifyGame(m->rom().sha256) == GameId::StreetsOfRage2)
                installSor2ExtrasMod(*m, std::move(menu));
            else if (identifyGame(m->rom().sha256) == GameId::StreetsOfRage)
                installSor1ExtrasMod(*m, std::move(menu));
            else if (identifyGame(m->rom().sha256) == GameId::StreetsOfRage3)
                installSor3ExtrasMod(*m, std::move(menu));
            else
                installExtrasMod(*m, std::move(menu));
        }
        long pokeAddr = -1;
        int pokeValue = 0, pokeFrame = 0, pokeUntil = -1, pokeWidth = 8;
        if (const char* e = std::getenv("MD_POKE_ADDR")) pokeAddr = std::strtol(e, nullptr, 0);
        if (const char* e = std::getenv("MD_POKE_VALUE")) pokeValue = static_cast<int>(std::strtol(e, nullptr, 0));
        if (const char* e = std::getenv("MD_POKE_FRAME")) pokeFrame = std::atoi(e);
        if (const char* e = std::getenv("MD_POKE_UNTIL")) pokeUntil = std::atoi(e);
        if (const char* e = std::getenv("MD_POKE_WIDTH")) pokeWidth = std::atoi(e);
        for (int i = 0; i < frames; ++i) {
            in.port1 = 0;
            in.port2 = 0;
            if (startFrame >= 0 && i >= startFrame && i < startFrame + 3) in.port1 |= 0x0080;
            if (downFrame >= 0 && i >= downFrame && i < downFrame + 3) in.port1 |= 0x0002;
            if (start2Frame >= 0 && i >= start2Frame && i < start2Frame + 3) in.port1 |= 0x0080;
            for (const auto& ev : inputScript)
                if (i >= ev.frame && i < ev.frame + ev.duration) in.port1 |= ev.mask;
            for (const auto& ev : inputScript2)
                if (i >= ev.frame && i < ev.frame + ev.duration) in.port2 |= ev.mask;
            m->runFrame(in);
            if (pokeAddr >= 0 && i >= pokeFrame && i <= pokeUntil) {
                switch (pokeWidth) {
                case 16: m->bus().write16(static_cast<u32>(pokeAddr), static_cast<u16>(pokeValue)); break;
                case 32: m->bus().write32(static_cast<u32>(pokeAddr), static_cast<u32>(pokeValue)); break;
                default: m->bus().write8(static_cast<u32>(pokeAddr), static_cast<u8>(pokeValue)); break;
                }
            }
        }
        std::printf("vdp regs:");
        for (int i = 0; i < 24; ++i) std::printf(" %02X", m->bus().vdp().registers()[i]);
        std::printf("\n");
        std::string prefix = argc >= 5 ? argv[4] : joinPath(findProjectRoot(), "build/mem");
        {
            std::ofstream f(prefix + "_vram.bin", std::ios::binary);
            for (u32 i = 0; i < 0x10000; ++i) { char c = static_cast<char>(m->bus().vdp().peekVram(i)); f.write(&c, 1); }
        }
        {
            std::ofstream f(prefix + "_cram.bin", std::ios::binary);
            for (u32 i = 0; i < 64; ++i) { u16 v = m->bus().vdp().peekCram(i); char c[2] = { char(v >> 8), char(v) }; f.write(c, 2); }
        }
        {
            std::ofstream f(prefix + "_vsram.bin", std::ios::binary);
            for (u32 i = 0; i < 64; ++i) { u16 v = m->bus().vdp().peekVsram(i); char c[2] = { char(v >> 8), char(v) }; f.write(c, 2); }
        }
        {
            std::ofstream f(prefix + "_z80ram.bin", std::ios::binary);
            f.write(reinterpret_cast<const char*>(m->bus().z80Ram()), m->bus().z80RamSize());
        }
        {
            std::ofstream f(prefix + "_ram.bin", std::ios::binary);
            f.write(reinterpret_cast<const char*>(m->bus().ram()), 0x10000);
        }
        {
            std::ofstream f(prefix + "_fb.bin", std::ios::binary);
            f.write(reinterpret_cast<const char*>(m->framebuffer().pixels.data()),
                    static_cast<std::streamsize>(m->framebuffer().pixels.size() * 4));
        }
        saveSramEnv(m->bus());
        std::printf("dumpmem: wrote %s_{vram,cram,vsram,ram,fb}.bin at frame %d\n", prefix.c_str(), frames);
        return 0;
    }
    if (cmd == "boot") {
        Log::instance().setFile(joinPath(findProjectRoot(), "build/retrotool.log"));
        Log::instance().setDebugEnabled(std::getenv("MD_DEBUG") != nullptr);
        Machine m;
        std::string err;
        if (!m.loadRom(romPath, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        if (const char* e = std::getenv("MD_PATCH")) applyRomPatches(m, e);
        if (!m.start(err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        loadSramEnv(m.bus());
        applySixButtonEnv(m);
        if (std::getenv("MD_INTERP")) m.setInterpreted(true);
        if (std::getenv("MD_HQ_AUDIO")) m.setHighQualityAudio(true);
        if (std::getenv("MD_BASS_BOOST")) m.setBassBoost(true);
        // Watch a memory address: prints the writing PC whenever it changes.
        if (const char* e = std::getenv("MD_WATCH_ADDR")) {
            const u32 watch = static_cast<u32>(std::strtoul(e, nullptr, 0));
            m.bus().accessHook = [watch, &m](u32 addr, bool write, u32 value) {
                if (!write || addr != watch) return;
                const u32 pc = m.cpu().pc;
                std::printf("WATCH frame=%llu %06X = %04X pc=%06X\n",
                            static_cast<unsigned long long>(m.frameCount()), addr, value, pc);
                std::fflush(stdout);
            };
        }
        // Native game mods (same code the release game uses). EXTRAS adds a
        // third title-menu entry that opens the host settings panel; headless
        // it just reports the selection.
        if (std::getenv("MD_MOD_EXTRAS")) {
            ExtrasMenu menu;
            menu.itemCount = [] { return 3; };
            menu.item = [](int i) {
                static const char* labels[] = {"MASTER VOLUME", "MUSIC VOLUME", "SFX VOLUME"};
                static const char* values[] = {"60", "100", "100"};
                return ExtrasMenuItem{labels[i], values[i]};
            };
            menu.adjust = [](int, int) {};
            if (identifyGame(m.rom().sha256) == GameId::GoldenAxe2)
                installGa2ExtrasMod(m, std::move(menu));
            else if (identifyGame(m.rom().sha256) == GameId::GoldenAxe)
                installGa1ExtrasMod(m, std::move(menu));
            else if (identifyGame(m.rom().sha256) == GameId::GoldenAxe3)
                installGa3ExtrasMod(m, std::move(menu));
            else if (identifyGame(m.rom().sha256) == GameId::ThreeNinjasKickBack)
                installNinjaExtrasMod(m, std::move(menu));
            else if (identifyGame(m.rom().sha256) == GameId::StreetsOfRage2)
                installSor2ExtrasMod(m, std::move(menu));
            else if (identifyGame(m.rom().sha256) == GameId::StreetsOfRage)
                installSor1ExtrasMod(m, std::move(menu));
            else if (identifyGame(m.rom().sha256) == GameId::StreetsOfRage3)
                installSor3ExtrasMod(m, std::move(menu));
            else
                installExtrasMod(m, std::move(menu));
        }
        int frames = argc >= 4 ? std::atoi(argv[3]) : 120;
        InputState in;
        if (std::getenv("MD_START")) in.port1 = 0x0080; // Start (active-high mask)
        const u16 startHeld = in.port1;
        int startFrame = -1;
        if (const char* e = std::getenv("MD_START_FRAME")) startFrame = std::atoi(e);
        int downFrame = -1;
        if (const char* e = std::getenv("MD_DOWN_FRAME")) downFrame = std::atoi(e);
        int start2Frame = -1;
        if (const char* e = std::getenv("MD_START2_FRAME")) start2Frame = std::atoi(e);
        int buttonFrame = -1, buttonEvery = 0, buttonHold = 6, buttonEnd = 0x7FFFFFFF;
        unsigned buttonMask = 0;
        if (const char* e = std::getenv("MD_BTN_FRAME")) buttonFrame = std::atoi(e);
        if (const char* e = std::getenv("MD_BTN_EVERY")) buttonEvery = std::atoi(e);
        if (const char* e = std::getenv("MD_BTN_HOLD")) buttonHold = std::atoi(e);
        if (const char* e = std::getenv("MD_BTN_END")) buttonEnd = std::atoi(e);
        if (const char* e = std::getenv("MD_BTN_MASK")) buttonMask = static_cast<unsigned>(std::strtoul(e, nullptr, 0));
        int button2Frame = -1, button2Every = 0, button2Hold = 6, button2End = 0x7FFFFFFF;
        unsigned button2Mask = 0;
        if (const char* e = std::getenv("MD_BTN2_FRAME")) button2Frame = std::atoi(e);
        if (const char* e = std::getenv("MD_BTN2_EVERY")) button2Every = std::atoi(e);
        if (const char* e = std::getenv("MD_BTN2_HOLD")) button2Hold = std::atoi(e);
        if (const char* e = std::getenv("MD_BTN2_END")) button2End = std::atoi(e);
        if (const char* e = std::getenv("MD_BTN2_MASK")) button2Mask = static_cast<unsigned>(std::strtoul(e, nullptr, 0));
        std::vector<ScriptEvent> inputScript = parseInputScript(std::getenv("MD_INPUT_SCRIPT"));
        std::vector<ScriptEvent> inputScript2 = parseInputScript(std::getenv("MD_INPUT2_SCRIPT"));
        InputMovie movie;
        if (const char* e = std::getenv("MD_MOVIE")) {
            if (!movie.load(e)) {
                std::fprintf(stderr, "retrotool: cannot read input movie %s\n", e);
                return 2;
            }
            std::printf("movie: %zu frames from %s\n", movie.port1.size(), e);
        }
        auto t0 = std::chrono::high_resolution_clock::now();
        int shotEvery = 0;
        if (const char* e = std::getenv("MD_SHOT_EVERY")) shotEvery = std::atoi(e);
        int shotFrom = 0;
        if (const char* e = std::getenv("MD_SHOT_FROM")) shotFrom = std::atoi(e);
        int pcTraceEvery = 0, pcTraceFrom = 0;
        if (const char* e = std::getenv("MD_PC_TRACE_EVERY")) pcTraceEvery = std::atoi(e);
        if (const char* e = std::getenv("MD_PC_TRACE_FROM")) pcTraceFrom = std::atoi(e);
        // Block-level trace used to catch a derail: once the guest PC drops
        // below the ROM entry area (boot code) the last 48 block addresses are
        // printed, which shows the branch/call that went wrong.
        int blockTraceFrom = -1;
        if (const char* e = std::getenv("MD_BLOCK_TRACE_FROM")) blockTraceFrom = std::atoi(e);
        // Block execution histogram for a frame range ("from:to"): shows which
        // guest code dominates a scene, e.g. the title-menu idle loop.
        int blockHistFrom = -1, blockHistTo = -1;
        if (const char* e = std::getenv("MD_BLOCK_HIST")) std::sscanf(e, "%d:%d", &blockHistFrom, &blockHistTo);
        std::unordered_map<u32, u64> blockHist;
        int currentFrame = 0;
        bool blockCaught = false;
        std::vector<u32> blockRing;
        std::vector<u32> spRing;
        if (blockTraceFrom >= 0 || blockHistFrom >= 0) {
            m.setBlockObserver([&](M68KState& s) {
                if (blockHistFrom >= 0 && currentFrame >= blockHistFrom && currentFrame <= blockHistTo)
                    ++blockHist[s.pc];
                if (blockTraceFrom < 0 || currentFrame < blockTraceFrom || blockCaught) return;
                if (!blockRing.empty() && blockRing.back() == s.pc) return;
                blockRing.push_back(s.pc);
                spRing.push_back(s.a[7]);
                if (blockRing.size() > 256) { blockRing.erase(blockRing.begin()); spRing.erase(spRing.begin()); }
                if ((s.pc >= 0x320 && s.pc < 0x4E0) || s.pc == 0x200) {
                    blockCaught = true;
                    std::printf("DERAIL frame=%d\n", currentFrame);
                    for (size_t k = 0; k < blockRing.size(); ++k)
                        std::printf("  B $%06X A7=$%08X\n", blockRing[k], spRing[k]);
                    std::fflush(stdout);
                }
            });
        }
        long pokeAddr = -1;
        int pokeValue = 0, pokeFrame = -1, pokeUntil = -1, pokeWidth = 8;
        if (const char* e = std::getenv("MD_POKE_ADDR")) pokeAddr = std::strtol(e, nullptr, 0);
        if (const char* e = std::getenv("MD_POKE_VALUE")) pokeValue = static_cast<int>(std::strtol(e, nullptr, 0));
        if (const char* e = std::getenv("MD_POKE_FRAME")) pokeFrame = std::atoi(e);
        if (const char* e = std::getenv("MD_POKE_UNTIL")) pokeUntil = std::atoi(e);
        if (const char* e = std::getenv("MD_POKE_WIDTH")) pokeWidth = std::atoi(e);
        if (pokeUntil < 0) pokeUntil = pokeFrame;
        // Additional pokes: "addr:value:from:until:width;..." (all numbers may
        // be decimal or 0x-prefixed).
        struct PokeEvent { u32 addr; u32 value; int from, until, width; };
        std::vector<PokeEvent> pokes;
        if (pokeAddr >= 0)
            pokes.push_back({static_cast<u32>(pokeAddr), static_cast<u32>(pokeValue), pokeFrame, pokeUntil, pokeWidth});
        if (const char* e = std::getenv("MD_POKES")) {
            const std::string spec = e;
            size_t pos = 0;
            while (pos <= spec.size()) {
                const size_t sep = spec.find(';', pos);
                const std::string token = spec.substr(pos, sep == std::string::npos ? std::string::npos : sep - pos);
                unsigned long addr = 0, value = 0;
                int from = 0, until = 0, width = 8;
                if (std::sscanf(token.c_str(), "%li:%li:%d:%d:%d", &addr, &value, &from, &until, &width) >= 4)
                    pokes.push_back({static_cast<u32>(addr), static_cast<u32>(value), from, until, width});
                if (sep == std::string::npos) break;
                pos = sep + 1;
            }
        }
        std::vector<u32> ramTrace;
        int ramTraceEvery = 1, ramTraceFrom = 0;
        if (const char* e = std::getenv("MD_RAM_TRACE")) {
            const std::string spec = e;
            size_t pos = 0;
            while (pos <= spec.size()) {
                const size_t comma = spec.find(',', pos);
                const std::string token = spec.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
                ramTrace.push_back(static_cast<u32>(std::strtoul(token.c_str(), nullptr, 0)));
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        }
        if (const char* e = std::getenv("MD_RAM_TRACE_EVERY")) ramTraceEvery = std::max(1, std::atoi(e));
        if (const char* e = std::getenv("MD_RAM_TRACE_FROM")) ramTraceFrom = std::atoi(e);
        std::vector<u32> vramTrace;
        if (const char* e = std::getenv("MD_VRAM_TRACE")) {
            const std::string spec = e;
            size_t pos = 0;
            while (pos <= spec.size()) {
                const size_t comma = spec.find(',', pos);
                const std::string token = spec.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
                vramTrace.push_back(static_cast<u32>(std::strtoul(token.c_str(), nullptr, 0)));
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        }
        const bool audioProbe = std::getenv("MD_AUDIO_PROBE") != nullptr;
        // Optional mid-run channel patch dump: MD_AUDIO_CHANNELS_FRAME=<frame>.
        // The end-of-run dump only shows whatever state the music happens to be
        // in after the last frame, which is usually a release/idle gap.
        int channelDumpFrame = -1;
        int channelDumpEvery = 0;
        int channelDumpTo = -1;
        if (const char* e = std::getenv("MD_AUDIO_CHANNELS_FRAME")) channelDumpFrame = std::atoi(e);
        if (const char* e = std::getenv("MD_AUDIO_CHANNELS_EVERY")) channelDumpEvery = std::atoi(e);
        if (const char* e = std::getenv("MD_AUDIO_CHANNELS_TO")) channelDumpTo = std::atoi(e);
        double audioSumSq = 0.0;
        int audioPeak = 0;
        unsigned long long audioFramesProbe = 0;
        unsigned long long audioNonZero = 0;
        int audioMaxDelta = 0;
        unsigned long long audioClicks = 0;
        int audioPrevL = 0;
        unsigned long long audioZeroCross = 0;
        std::ofstream audioWav;
        if (const char* e = std::getenv("MD_AUDIO_WAV")) {
            audioWav.open(e, std::ios::binary | std::ios::trunc);
            if (audioWav) { char hdr[44]{}; audioWav.write(hdr, sizeof hdr); }
        }
        for (int i = 0; i < frames; ++i) {
            currentFrame = i;
            in.port1 = startHeld;
            in.port2 = 0;
            if (startFrame >= 0 || downFrame >= 0 || start2Frame >= 0 ||
                buttonFrame >= 0 || button2Frame >= 0) {
                if (startFrame >= 0 && i >= startFrame && i < startFrame + 3) in.port1 |= 0x0080;
                if (downFrame >= 0 && i >= downFrame && i < downFrame + 3) in.port1 |= 0x0002;
                if (start2Frame >= 0 && i >= start2Frame && i < start2Frame + 3) in.port1 |= 0x0080;
                if (buttonFrame >= 0 && i >= buttonFrame && i < buttonEnd && buttonMask) {
                    bool press = buttonEvery > 0
                        ? ((i - buttonFrame) % buttonEvery) < buttonHold
                        : (i < buttonFrame + buttonHold);
                    if (press) in.port1 |= static_cast<u16>(buttonMask);
                }
                if (button2Frame >= 0 && i >= button2Frame && i < button2End && button2Mask) {
                    bool press = button2Every > 0
                        ? ((i - button2Frame) % button2Every) < button2Hold
                        : (i < button2Frame + button2Hold);
                    if (press) in.port1 |= static_cast<u16>(button2Mask);
                }
            }
            for (const auto& ev : inputScript) {
                if (i >= ev.frame && i < ev.frame + ev.duration)
                    in.port1 |= ev.mask;
            }
            for (const auto& ev : inputScript2) {
                if (i >= ev.frame && i < ev.frame + ev.duration)
                    in.port2 |= ev.mask;
            }
            if (i < movie.port1.size()) {
                in.port1 = movie.port1[i];
                in.port2 = movie.port2[i];
            }
            m.runFrame(in);
            const bool dumpThisFrame = i == channelDumpFrame ||
                (channelDumpEvery > 0 && i >= channelDumpFrame &&
                 (channelDumpTo < 0 || i <= channelDumpTo) &&
                 ((i - channelDumpFrame) % channelDumpEvery) == 0);
            if (dumpThisFrame && m.bus().ym2612()) {
                const auto* ym = m.bus().ym2612();
                std::printf("CHDUMP frame=%d\n", i);
                for (u32 ch = 0; ch < 6; ++ch) {
                    std::printf("  ch%u alg=%u pan=%u fnumL=%02X fnumH=%02X |",
                                ch + 1, ym->channelAlgorithm(ch), ym->channelPan(ch),
                                ym->operatorReg(ch, 0, 0xA0), ym->operatorReg(ch, 0, 0xA4));
                    for (u32 op = 0; op < 4; ++op)
                        std::printf(" o%u[mul=%X tl=%02X ar=%02X dr=%02X sr=%02X rr/sl=%02X e=%d s=%d]",
                                    op, ym->operatorReg(ch, op, 0x30) & 0x0F,
                                    ym->operatorReg(ch, op, 0x40) & 0x7F,
                                    ym->operatorReg(ch, op, 0x50) & 0x1F,
                                    ym->operatorReg(ch, op, 0x60) & 0x1F,
                                    ym->operatorReg(ch, op, 0x70) & 0x1F,
                                    ym->operatorReg(ch, op, 0x80),
                                    ym->operatorEnv(ch, op), ym->operatorState(ch, op));
                    std::printf("\n");
                }
                std::fflush(stdout);
            }
            if (pcTraceEvery > 0 && i >= pcTraceFrom && (i % pcTraceEvery) == 0) {
                std::printf("PC %d $%06X SR=%04X\n", i, m.cpu().pc, m.cpu().sr & 0xFFFF);
                std::fflush(stdout);
            }
            if (!ramTrace.empty() && i >= ramTraceFrom && (i % ramTraceEvery) == 0) {
                std::printf("RT %d", i);
                for (u32 a : ramTrace) std::printf(" %04X=%04X", a, m.bus().read16(a));
                std::printf("\n");
                std::fflush(stdout);
            }
            if (!vramTrace.empty() && i >= ramTraceFrom && (i % ramTraceEvery) == 0) {
                std::printf("VT %d", i);
                for (u32 a : vramTrace)
                    std::printf(" %04X=%02X%02X", a, m.bus().vdp().peekVram(a & 0xFFFE),
                                m.bus().vdp().peekVram((a & 0xFFFE) + 1));
                std::printf("\n");
                std::fflush(stdout);
            }
            if (!pokes.empty()) {
                for (const auto& p : pokes) {
                    if (i < p.from || i > p.until) continue;
                    switch (p.width) {
                    case 16: m.bus().write16(p.addr, static_cast<u16>(p.value)); break;
                    case 32: m.bus().write32(p.addr, p.value); break;
                    default: m.bus().write8(p.addr, static_cast<u8>(p.value)); break;
                    }
                }
            }
            if (audioProbe || audioWav.is_open()) {
                s16 abuf[2048 * 2];
                u32 got = m.audioMixer().pull(abuf, 2048, true);
                if (audioWav.is_open())
                    audioWav.write(reinterpret_cast<const char*>(abuf),
                                   static_cast<std::streamsize>(got) * 2 * sizeof(s16));
                if (audioProbe) {
                    for (u32 k = 0; k < got * 2; ++k) {
                        int v = abuf[k];
                        int a = v < 0 ? -v : v;
                        if (a > audioPeak) audioPeak = a;
                        audioSumSq += static_cast<double>(v) * static_cast<double>(v);
                        if (v != 0) ++audioNonZero;
                        if ((k & 1) == 0) {
                            int d = v - audioPrevL;
                            if (d < 0) d = -d;
                            if (d > audioMaxDelta) audioMaxDelta = d;
                            if (d > 12000) ++audioClicks;
                            if ((audioPrevL < 0 && v >= 0) || (audioPrevL >= 0 && v < 0)) ++audioZeroCross;
                            audioPrevL = v;
                        }
                    }
                    audioFramesProbe += got;
                }
            }
            if (shotEvery > 0 && i >= shotFrom && i > 0 && (i % shotEvery) == 0) {
                char name[512];
                std::snprintf(name, sizeof name, "%s_%05d.bmp",
                              joinPath(findProjectRoot(), "build/shot").c_str(), i);
                m.framebuffer().saveBmp(name);
            }
        }
        if (!blockHist.empty()) {
            std::vector<std::pair<u64, u32>> top;
            top.reserve(blockHist.size());
            for (const auto& [pc, n] : blockHist) top.push_back({n, pc});
            std::sort(top.begin(), top.end(), std::greater<>());
            std::printf("block histogram frames %d-%d (%zu sites):\n",
                        blockHistFrom, blockHistTo, top.size());
            for (size_t k = 0; k < top.size() && k < 80; ++k)
                std::printf("  %10llu  $%06X\n", (unsigned long long)top[k].first, top[k].second);
            std::fflush(stdout);
        }
        if (audioWav.is_open()) {
            const auto dataBytes = static_cast<u32>(static_cast<std::streamoff>(audioWav.tellp()) - 44);
            audioWav.seekp(0);
            auto w32 = [&](u32 v) { char b[4] = {char(v), char(v >> 8), char(v >> 16), char(v >> 24)}; audioWav.write(b, 4); };
            auto w16 = [&](u16 v) { char b[2] = {char(v), char(v >> 8)}; audioWav.write(b, 2); };
            audioWav.write("RIFF", 4); w32(36 + dataBytes); audioWav.write("WAVE", 4);
            audioWav.write("fmt ", 4); w32(16); w16(1); w16(2); w32(kAudioSampleRate);
            w32(kAudioSampleRate * 4); w16(4); w16(16);
            audioWav.write("data", 4); w32(dataBytes);
            audioWav.close();
            std::printf("audio wav: %u bytes at %u Hz\n", dataBytes, kAudioSampleRate);
        }
        saveSramEnv(m.bus());
        if (const char* e = std::getenv("MD_DUMP_RAM")) {
            std::ofstream f(toWide(e), std::ios::binary);
            if (f) f.write(reinterpret_cast<const char*>(m.bus().ram()), 0x10000);
        }
        auto t1 = std::chrono::high_resolution_clock::now();
        double sec = std::chrono::duration<double>(t1 - t0).count();
        if (audioProbe) {
            double rms = audioFramesProbe ? std::sqrt(audioSumSq / (static_cast<double>(audioFramesProbe) * 2.0)) : 0.0;
            std::printf("audio probe: frames=%llu samples=%llu peak=%d rms=%.1f nonzero=%llu zc=%llu maxdelta=%d clicks=%llu dropped=%llu",
                        audioFramesProbe, audioFramesProbe * 2, audioPeak, rms, audioNonZero,
                        audioZeroCross, audioMaxDelta, audioClicks,
                        static_cast<unsigned long long>(m.droppedAudioSamples()));
            if (m.bus().ym2612()) {
                std::printf(" ym_dac_writes=%llu ym_writes=%llu ym_keyon=%llu keyon_ch=",
                            m.bus().ym2612()->dacWrites(), m.bus().ym2612()->writes(),
                            m.bus().ym2612()->keyOnWrites());
                for (u32 ch = 0; ch < 6; ++ch)
                    std::printf("%llu%s", m.bus().ym2612()->keyOnChannel(ch), ch < 5 ? "," : "");
            }
            if (m.bus().psg()) std::printf(" psg_writes=%llu", m.bus().psg()->writes());
            if (m.bus().ym2612()) {
                const auto* ym = m.bus().ym2612();
                for (u32 ch = 0; ch < 6; ++ch) {
                    const unsigned long long samples = ym->channelSamples(ch);
                    const double chRms = samples ? static_cast<double>(ym->channelEnergy(ch)) / samples : 0.0;
                    std::printf(" ch%u[al=%u pan=%u rms=%.0f peak=%d n=%llu]", ch + 1,
                                ym->channelAlgorithm(ch), ym->channelPan(ch), chRms,
                                ym->channelPeak(ch),
                                static_cast<unsigned long long>(ym->channelSamples(ch)));
                }
                const unsigned long long ds = ym->dacSamples();
                std::printf(" dac[samples=%llu energy=%llu]", ds, ym->dacEnergy());
                std::printf("\n  ym regs:");
                const auto& counts = ym->registerWriteCounts();
                for (int a = 0; a < 0x100; ++a)
                    if (counts[a]) std::printf(" %02X:%u", a, counts[a]);
                std::printf("\n  ym 22=%02X 24=%02X 25=%02X 27=%02X 2A=%02X 2B=%02X\n",
                            ym->regValue(0x22), ym->regValue(0x24), ym->regValue(0x25),
                            ym->regValue(0x27), ym->regValue(0x2A), ym->regValue(0x2B));
                if (std::getenv("MD_AUDIO_CHANNELS")) {
                    for (u32 ch = 0; ch < 6; ++ch) {
                        std::printf("  ch%u alg=%u fb=%u pan=%u rms=%.0f fnumL=%02X fnumH=%02X pitch=%u |",
                                    ch + 1, ym->channelAlgorithm(ch), 0u, ym->channelPan(ch),
                                    ym->channelSamples(ch)
                                        ? static_cast<double>(ym->channelEnergy(ch)) /
                                              ym->channelSamples(ch)
                                        : 0.0,
                                    ym->operatorReg(ch, 0, 0xA0), ym->operatorReg(ch, 0, 0xA4),
                                    ym->channelPitchChanges(ch));
                        for (u32 op = 0; op < 4; ++op)
                            std::printf(" o%u[mul=%X tl=%02X ar=%02X dr=%02X sr=%02X rr/sl=%02X e=%d s=%d]",
                                        op, ym->operatorReg(ch, op, 0x30) & 0x0F,
                                        ym->operatorReg(ch, op, 0x40) & 0x7F,
                                        ym->operatorReg(ch, op, 0x50) & 0x1F,
                                        ym->operatorReg(ch, op, 0x60) & 0x1F,
                                        ym->operatorReg(ch, op, 0x70) & 0x1F,
                                        ym->operatorReg(ch, op, 0x80),
                                        ym->operatorEnv(ch, op), ym->operatorState(ch, op));
                        std::printf("\n");
                    }
                }
            }
            std::printf(" z80_ram_writes=%llu z80_io=%llu", static_cast<unsigned long long>(m.bus().z80RamWrites()),
                        static_cast<unsigned long long>(m.bus().z80Accesses()));
            std::printf(" z80_bank=%06X", m.bus().z80Bank());
            std::printf("\n  z80 out:");
            for (int p = 0; p < 0x100; ++p)
                if (m.bus().z80OutPorts()[p]) std::printf(" %02X:%u", p, m.bus().z80OutPorts()[p]);
            std::printf(" in:");
            for (int p = 0; p < 0x100; ++p)
                if (m.bus().z80InPorts()[p]) std::printf(" %02X:%u", p, m.bus().z80InPorts()[p]);
            std::printf("\n");
        }
        std::printf("frames=%d time=%.3fs fps=%.2f blocks=%llu x64=%llu bytes pc=$%06X\n",
                    frames, sec, frames / sec,
                    (unsigned long long)m.jit().stats().blocksCompiled,
                    (unsigned long long)m.jit().stats().x64Bytes,
                    m.cpu().pc);
        std::printf("vdp frame=%u dma=%u/%u audio_dropped=%llu\n",
                    m.bus().vdp().frameCount(), m.bus().vdp().dmaTransfers(),
                    m.bus().vdp().dmaBytes(), (unsigned long long)m.droppedAudioSamples());
        std::printf("vdp access: ctrl=%u dat=%u byte=%u vram=%u cram=%u vsram=%u reg=%u dma_req=%u rej=%u code=%02X\n",
                    m.bus().vdp().controlWrites(), m.bus().vdp().dataWrites(),
                    m.bus().vdp().dataByteWrites(),
                    m.bus().vdp().vramWrites(), m.bus().vdp().cramWrites(),
                    m.bus().vdp().vsramWrites(), m.bus().vdp().registerWrites(),
                    m.bus().vdp().dmaRequests(), m.bus().vdp().dmaRejected(),
                    m.bus().vdp().lastCode());
        std::printf("cpu: SR=%04X pc=$%06X\n", getSR(m.cpu()), m.cpu().pc);
        std::printf("cpu: D0=%08X D1=%08X D2=%08X D3=%08X D4=%08X D5=%08X D6=%08X D7=%08X\n",
                    m.cpu().d[0], m.cpu().d[1], m.cpu().d[2], m.cpu().d[3],
                    m.cpu().d[4], m.cpu().d[5], m.cpu().d[6], m.cpu().d[7]);
        std::printf("cpu: A0=%08X A1=%08X A2=%08X A3=%08X A4=%08X A5=%08X A6=%08X A7=%08X\n",
                    m.cpu().a[0], m.cpu().a[1], m.cpu().a[2], m.cpu().a[3],
                    m.cpu().a[4], m.cpu().a[5], m.cpu().a[6], m.cpu().a[7]);
        const auto* vregs = m.bus().vdp().registers();
        std::printf("state words: ff0020=%04X ff0022=%04X ff001C=%04X ff002A=%08X ff0032=%04X\n",
                    m.bus().read16(0xFF0020), m.bus().read16(0xFF0022),
                    m.bus().read16(0xFF001C), m.bus().read32(0xFF002A),
                    m.bus().read16(0xFF0032));
        std::printf("timers: ff00F6=%04X ff00F8=%04X ff00FA=%04X ff00FC=%04X ff00FE=%04X\n",
                    m.bus().read16(0xFF00F6), m.bus().read16(0xFF00F8),
                    m.bus().read16(0xFF00FA), m.bus().read16(0xFF00FC),
                    m.bus().read16(0xFF00FE));
        if (m.bus().z80()) {
            std::printf("z80: pc=%04X sp=%04X a=%02X f=%02X cycles=%llu insns=%llu halted=%d irq=%d iff1=%d im=%d bank=%06X\n",
                        m.bus().z80()->pc(), m.bus().z80()->sp(), m.bus().z80()->a(), m.bus().z80()->f(),
                        (unsigned long long)m.bus().z80()->cycles(),
                        (unsigned long long)m.bus().z80()->instructions(),
                        m.bus().z80()->halted() ? 1 : 0,
                        m.bus().z80()->interruptPending() ? 1 : 0,
                        m.bus().z80()->save().iff1, m.bus().z80()->save().im, m.bus().z80Bank());
            std::printf("z80 ram[0..15]:"); for (int i = 0; i < 16; ++i) std::printf(" %02X", m.bus().z80Ram()[i]); std::printf("\n");
            std::printf("z80 ram[16..95]:"); for (int i = 16; i < 96; ++i) std::printf(" %02X", m.bus().z80Ram()[i]); std::printf("\n");
            std::printf("z80 ram[1FF0..1FFF]:"); for (int i = 0x1FF0; i < 0x2000; ++i) std::printf(" %02X", m.bus().z80Ram()[i]); std::printf("\n");
        }
        std::printf("vdp regs: 0=%02X 1=%02X 2=%02X 3=%02X 4=%02X 5=%02X 7=%02X 10=%02X 11=%02X 12=%02X 13=%02X 15=%02X 16=%02X 17=%02X 18=%02X\n",
                    vregs[0], vregs[1], vregs[2], vregs[3], vregs[4], vregs[5], vregs[7],
                    vregs[10], vregs[11], vregs[12], vregs[13], vregs[15], vregs[16], vregs[17], vregs[18]);
        u32 vramNZ = 0, cramNZ = 0, ramNZ = 0;
        for (u32 i = 0; i < 0x10000; ++i) if (m.bus().vdp().peekVram(i)) ++vramNZ;
        for (u32 i = 0; i < 64; ++i) if (m.bus().vdp().peekCram(i)) ++cramNZ;
        for (u32 i = 0; i < 0x10000; ++i) if (m.bus().ram()[i]) ++ramNZ;
        u32 fbNZ = 0;
        for (u32 p : m.framebuffer().pixels) if (p != 0xFF000000u) ++fbNZ;
        std::printf("vram_nonzero=%u cram_nonzero=%u ram_nonzero=%u framebuffer_nonblack=%u\n",
                    vramNZ, cramNZ, ramNZ, fbNZ);
        std::printf("vram A:"); for (int i = 0; i < 8; ++i) std::printf(" %02X%02X", m.bus().vdp().peekVram(0xC000 + i*2), m.bus().vdp().peekVram(0xC001 + i*2)); std::printf("\n");
        std::printf("vram B:"); for (int i = 0; i < 8; ++i) std::printf(" %02X%02X", m.bus().vdp().peekVram(0xE000 + i*2), m.bus().vdp().peekVram(0xE001 + i*2)); std::printf("\n");
        std::printf("vram S:"); for (int i = 0; i < 8; ++i) std::printf(" %02X%02X", m.bus().vdp().peekVram(0xBC00 + i*2), m.bus().vdp().peekVram(0xBC01 + i*2)); std::printf("\n");
        std::printf("cram:"); for (int i = 0; i < 64; ++i) std::printf(" %03X", m.bus().vdp().peekCram(i)); std::printf("\n");
        if (std::getenv("MD_DUMP")) {
            std::printf("reg11=%02X reg13=%02X vsram:", vregs[11], vregs[13]);
            for (int i = 0; i < 8; ++i) std::printf(" %04X", m.bus().vdp().peekVsram(i));
            std::printf("\nplane A cells:");
            for (int i = 0; i < 16; ++i) std::printf(" %04X", m.bus().vdp().peekVram(0xC000 + i * 2) << 8 | m.bus().vdp().peekVram(0xC001 + i * 2));
            std::printf("\nplane B cells:");
            for (int i = 0; i < 16; ++i) std::printf(" %04X", m.bus().vdp().peekVram(0xE000 + i * 2) << 8 | m.bus().vdp().peekVram(0xE001 + i * 2));
            std::printf("\nhscroll:");
            for (int i = 0; i < 8; ++i) std::printf(" %04X", m.bus().vdp().peekVram(0xB800 + i * 4) << 8 | m.bus().vdp().peekVram(0xB801 + i * 4));
            std::printf("\nram 9C10:");
            for (int i = 0x9C10; i < 0x9C50; ++i) std::printf(" %02X", m.bus().ram()[i & 0xFFFF]);
            std::printf("\nram A410:");
            for (int i = 0xA410; i < 0xA450; ++i) std::printf(" %02X", m.bus().ram()[i & 0xFFFF]);
            std::printf("\n");
        }
        if (std::getenv("MD_NT")) {
            std::printf("nametable writers:");
            for (const auto& [pc, n] : m.bus().vdp().nametableWriters())
                std::printf(" %06X:%u", pc, n);
            std::printf("\n");
        }
        std::string shot = argc >= 5 ? argv[4] : joinPath(findProjectRoot(), "build/boot.ppm");
        bool shotOk = false;
        if (shot.size() > 4 && shot.substr(shot.size() - 4) == ".bmp")
            shotOk = m.framebuffer().saveBmp(shot);
        else
            shotOk = m.framebuffer().savePpm(shot);
        if (shotOk) std::printf("screenshot: %s\n", shot.c_str());
        return 0;
    }
    if (cmd == "info") return 0;
    usage();
    return 1;
}

