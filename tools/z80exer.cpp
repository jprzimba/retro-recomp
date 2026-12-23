// z80exer - runs a CP/M Z80 exerciser (zexdoc/zexall) against the Master
// System Z80 frontend through a minimal BDOS console harness.
//
// usage: z80exer <zexdoc.com> [maxMillionsOfInstructions]
//
// The program is loaded at 0100h, CALL 0005h is trapped for BDOS functions
// 2 (console output), 9 (print string) and 0 (exit), and the command at 0000h
// terminates. Output is streamed so a long run can be interrupted and still
// show which instruction groups passed.
#include "core/mastersystem/cpu/z80.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::mastersystem;

namespace {

class CpmBus : public Z80Bus {
public:
    std::array<u8, 0x10000> mem {};
    std::string output;

    u8 read(u16 address) override {
        return mem[address];
    }
    void write(u16 address, u8 value) override {
        mem[address] = value;
    }
    u8 in(u16) override {
        return 0xFF;
    }
    void out(u16, u8) override { }
};

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: z80exer <zexdoc.com|zexall.com> [maxMillionsOfInstructions]\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary | std::ios::ate);
    if (!in) {
        std::fprintf(stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    const auto size = in.tellg();
    std::vector<u8> program(static_cast<size_t>(size));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(program.data()), size);
    const unsigned long long maxInstructions = argc >= 3 ? std::strtoull(argv[2], nullptr, 10) * 1000000ull : 6000000000ull;

    CpmBus bus;
    if (program.size() > 0x10000 - 0x100) {
        std::fprintf(stderr, "program too large for CP/M memory\n");
        return 1;
    }
    std::memcpy(bus.mem.data() + 0x100, program.data(), program.size());

    Z80 cpu;
    cpu.init(&bus);
    cpu.reset();
    Z80::Regs regs = cpu.save();
    regs.pc = 0x0100;
    regs.sp = 0xDFF0;
    cpu.load(regs);

    auto print = [&](char c) {
        std::fputc(c, stdout);
        std::fflush(stdout);
    };
    unsigned long long executed = 0;
    bool finished = false;
    while (!finished && executed < maxInstructions) {
        const u16 pc = cpu.pc();
        if (pc == 0x0005) {
            const Z80::Regs r = cpu.save();
            // C = BDOS function, DE = parameter.
            const u8 fn = static_cast<u8>(r.bc & 0xFF);
            if (fn == 9) {
                u16 addr = r.de;
                for (int guard = 0; guard < 0x10000; ++guard) {
                    const u8 ch = bus.mem[addr++];
                    if (ch == '$') {
                        break;
                    }
                    print(static_cast<char>(ch));
                }
            } else if (fn == 2) {
                print(static_cast<char>(r.de & 0xFF));
            } else if (fn == 0) {
                finished = true;
                break;
            }
            // Return to the caller: pop the return address.
            const u16 sp = r.sp;
            const u16 ret = static_cast<u16>(bus.mem[sp] | (bus.mem[sp + 1] << 8));
            regs = r;
            regs.sp = static_cast<u16>(sp + 2);
            regs.pc = ret;
            cpu.load(regs);
            continue;
        }
        if (pc == 0x0000) {
            finished = true;
            break;
        }
        cpu.stepOne();
        ++executed;
    }
    std::printf("\n[z80exer] %llu instructions executed (%s)\n", executed, finished ? "finished" : "stopped at limit or warm boot");
    return finished ? 0 : 1;
}
