#include "megadrive/hardware/vdp/vdp.h"
#include "megadrive/hardware/memory/bus.h"
#include "megadrive/recompiler/m68k/state.h"
#include "common/log.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace RetroRecomp {

namespace {
u64 cpuCyclesNow(Bus* bus) {
    const M68KState* st = (bus && bus->cpuState()) ? bus->cpuState() : nullptr;
    return st ? st->totalCycles : 0;
}
} // namespace

Vdp::Vdp() { reset(false); }

void Vdp::reset(bool pal) {
    vram_.fill(0);
    cram_.fill(0);
    vsram_.fill(0);
    reg_.fill(0);
    address_ = 0;
    code_ = 0;
    controlLatch_ = false;
    status_ = pal ? 1 : 0;
    hvLatch_ = 0;
    hvLatched_ = false;
    pal_ = pal;
    vintPending_ = false;
    hintPending_ = false;
    z80VintPending_ = false;
    line_ = 0;
    hintCounter_ = 0;
    dmaBusy_ = false;
    dmaBusyUntil_ = 0;
    fillValue_ = 0;
    pendingFill_ = false;
    frameCount_ = 0;
    dmaTransfers_ = 0;
    dmaBytes_ = 0;
    controlWrites_ = 0;
    dataWrites_ = 0;
    vramWrites_ = 0;
    cramWrites_ = 0;
    vsramWrites_ = 0;
    registerWrites_ = 0;
    dmaRequests_ = 0;
    dmaRejected_ = 0;
    lastCode_ = 0;
    reg_[10] = 0xFF; // HInt disabled on power-up, matching hardware behavior.
}

int Vdp::displayHeight() const {
    // Mode 5: 224 or 240 lines. Register #1 bits 3/4 select the V28/V30 mode.
    return (reg_[1] & 0x08) ? 240 : 224;
}

u16 Vdp::readData() {
    flushPendingFill();
    // Any data-port access clears the control-port write-pending flag, so a
    // following control write starts a fresh command/register write instead
    // of being taken as the second half of the previous command word.
    controlLatch_ = false;
    u16 v = 0;
    switch (code_ & 0x1F) {
    case 0x00: // VRAM read
        v = static_cast<u16>(readVramWord(address_));
        break;
    case 0x08: // CRAM read
        v = static_cast<u16>(readCram(address_));
        break;
    case 0x04: // VSRAM read
        v = static_cast<u16>(readVsram(address_));
        break;
    default:
        v = 0;
        break;
    }
    // Register 15 is an unsigned auto-increment ($80 = +128, one
    // 64-cell nametable row; Sonic 2's loader fills empty cells with a
    // +$80 column stride). Verified against Kega Fusion VRAM dumps.
    address_ = static_cast<u16>(address_ + reg_[15]);
    return v;
}

void Vdp::writeData(u16 value) {
    writeDataWord(value, static_cast<u8>(value));
}

void Vdp::writeDataWord(u16 value, u8 fillByte) {
    ++dataWrites_;
    controlLatch_ = false;
    dataLatch_ = value;
    fillValue_ = fillByte;
    // A data write right after a DMA fill trigger supplies the fill byte
    // before the first transfer cycle (Sonic's ClearVRAM pattern).
    flushPendingFill();
    switch (code_ & 0x0F) {
    case 0x01:
        ++vramWrites_;
        vramWriteWord(address_, value);
        break;
    case 0x03:
        ++cramWrites_;
        cramWrite(address_, value);
        break;
    case 0x05:
        ++vsramWrites_;
        vsramWrite(address_, value);
        break;
    default: break;
    }
    address_ = static_cast<u16>(address_ + reg_[15]);
}

void Vdp::writeDataByte(u16 value, bool odd) {
    ++dataByteWrites_;
    const u16 b = static_cast<u16>(value & 0xFF);
    const u16 merged = odd ? static_cast<u16>((dataLatch_ & 0xFF00u) | b) : static_cast<u16>((dataLatch_ & 0x00FFu) | (b << 8));
    // The fill byte is the byte actually written, even for an even-address
    // byte write (where it lands in the high half of the merged word);
    // taking the merged low byte would reuse whatever the latch held last
    // (Golden Axe fills plane A with a $00 byte write and got $EE).
    writeDataWord(merged, static_cast<u8>(b));
}

u16 Vdp::readControl() {
    flushPendingFill();
    controlLatch_ = false;
    // The status register always returns bits 13, 12 and 10 set; bit 9 (FIFO
    // empty) stays asserted because the FIFO is not modelled. Code that polls
    // 0x0200 before touching the data port (and there is such code in the
    // stage-end/boss path) would otherwise spin forever with the display
    // already blanked, which looks like a crash.
    u16 s = static_cast<u16>(status_ | 0x3600);
    if (!displayEnabled()) s |= 0x08;
    if (line_ >= displayHeight()) s |= 0x08;
    if (dmaBusy_ || cpuCyclesNow(bus_) < dmaBusyUntil_) s |= 0x02;
    // HBlank flag (bit 2): asserted while the dot counter is past the active
    // pixels. Derived from the 68000 cycle position inside the line (same
    // model as readHV) so raster-synchronised code polling the status port
    // with interrupts masked still makes progress — Sonic 2's VRAM upload
    // routine spins on this bit during level loads and would hang forever
    // if it were never asserted.
    {
        const M68KState* st = (bus_ && bus_->cpuState()) ? bus_->cpuState() : nullptr;
        bool hblank = false;
        if (st && line_ < displayHeight()) {
            const u32 lines = (displayHeight() > kActiveLinesNtsc) ? kLinesPerFramePal : kLinesPerFrameNtsc;
            const u32 lineStart = static_cast<u32>((static_cast<u64>(kM68kFrameCycles) * static_cast<u32>(line_)) / lines);
            const u32 cyclesPerLine = kM68kFrameCycles / lines;
            const u32 inLine = st->cycles > lineStart ? st->cycles - lineStart : 0;
            const u32 dot = cyclesPerLine ? (inLine * 342u) / cyclesPerLine : 0;
            hblank = dot >= static_cast<u32>(displayWidth());
        }
        if (hblank) s |= 0x04;
        status_ = static_cast<u16>(hblank ? (status_ | 0x04) : (status_ & ~0x04));
    }
    vintPending_ = false;
    hintPending_ = false;
    status_ &= static_cast<u16>(~0x80);
    return s;
}

void Vdp::writeControl(u16 value) {
    flushPendingFill();
    ++controlWrites_;
    if (controlWrites_ < 600) {
        logDebug("VDP ctrl %04X latch=%d addr=%04X code=%02X pc=%06X", value, controlLatch_ ? 1 : 0,
                 address_, code_, bus_ && bus_->cpuState() ? bus_->cpuState()->pc : 0);
    }
    if (!controlLatch_) {
        if ((value & 0xC000) == 0x8000) {
            writeRegister(static_cast<u8>((value >> 8) & 0x1F), static_cast<u8>(value & 0xFF));
            // Writing a VDP register clears the code register (hardware
            // behaviour verified on real hardware; Golden Axe II relies on
            // it for the SEGA logo sequence, where data-port writes after
            // register writes must be ignored instead of landing in VRAM).
            code_ = 0;
            return;
        }
        address_ = static_cast<u16>(value & 0x3FFF);
        code_ = static_cast<u8>((value >> 14) & 0x03);
        controlLatch_ = true;
        return;
    }
    controlLatch_ = false;
    address_ = static_cast<u16>(((value & 0x03) << 14) | (address_ & 0x3FFF));
    code_ = static_cast<u8>((code_ & 0x03) | ((value >> 2) & 0x3C));
    lastCode_ = code_;
    if (code_ & 0x20) {
        ++dmaRequests_;
        if ((reg_[1] & 0x10) || ((reg_[23] >> 6) == 2))
            executeDma();
        else {
            ++dmaRejected_;
            logDebug("VDP DMA rejected: code=%02X reg1=%02X reg23=%02X addr=%04X pc=%06X", code_, reg_[1], reg_[23], address_,
                     bus_ && bus_->cpuState() ? bus_->cpuState()->pc : 0);
        }
    }
}

void Vdp::writeRegister(u8 index, u8 value) {
    index &= 0x1F;
    if (index >= reg_.size()) return;
    ++registerWrites_;
    u8 old = reg_[index];
    reg_[index] = value;
    if (index == 1) logDebug("VDP reg1 write: %02X -> %02X f=%u line=%d pc=%06X", old, value,
                             frameCount_, line_, bus_ && bus_->cpuState() ? bus_->cpuState()->pc : 0);
    if (index == 10) logDebug("VDP reg10 write: %02X -> %02X f=%u line=%d pc=%06X", old, value,
                              frameCount_, line_, bus_ && bus_->cpuState() ? bus_->cpuState()->pc : 0);
    if (index == 0) {
        // HInt enable / counter reload.
        if (!(value & 0x10)) hintPending_ = false;
        if (value & 0x10) hintCounter_ = reg_[10];
    } else if (index == 10) {
        // Writing the reload value does not reset the running counter:
        // it takes effect at the next expiry. 3 Ninjas Kick Back's HInt
        // handler writes reg10=$FF on entry and expects the already
        // reloaded shorter period to elapse once more in the same frame.
    } else if (index == 1 && (value & 0x20) && (old & 0x20) == 0) {
        // VInt enable: an interrupt is requested at the next VBlank.
    }
}

void Vdp::executeDma() {
    u32 length = static_cast<u32>(reg_[19]) | (static_cast<u32>(reg_[20]) << 8);
    if (length == 0) length = 0x10000;
    u8 type = static_cast<u8>((reg_[23] >> 6) & 3);
    // The DMA source address registers hold A1-A23 (a word address). The byte
    // address is therefore the register value shifted left by one.
    const u32 sourceReg = static_cast<u32>(reg_[21]) | (static_cast<u32>(reg_[22]) << 8) |
        (static_cast<u32>(reg_[23] & 0x7F) << 16);
    const u32 byteAddr = (sourceReg << 1) & 0xFFFFFFu;
    u32 dmaSource = byteAddr & 0x3FFFFF;
    if (byteAddr >= 0xE00000u) {
        // 68k work RAM window; the low 16 bits index the 64 KB RAM.
        dmaSource = 0xFF0000u | (byteAddr & 0xFFFFu);
    } else if (byteAddr >= 0xA00000u && byteAddr < 0xA10000u) {
        dmaSource = 0xA00000u | (byteAddr & 0xFFFFu);
    }
    u32 dest = address_;
    dmaBusy_ = true;
    dmaTransfers_++;
    dmaBytes_ += length * 2;
    if (std::getenv("MD_DMA") && (code_ & 0x0F) == 0x03) {
        std::printf("CRAM DMA f=%u pc=%06X sr=%04X cyc=%u line=%d type=%u len=%u reg=%06X byte=%06X src=%06X dst=%04X fill=%02X\n",
                    frameCount_, bus_ && bus_->cpuState() ? bus_->cpuState()->pc : 0,
                    bus_ && bus_->cpuState() ? getSR(*bus_->cpuState()) : 0,
                    bus_ && bus_->cpuState() ? bus_->cpuState()->cycles : 0, line_,
                    type, length, sourceReg, byteAddr, dmaSource, dest, fillValue_);
        std::fflush(stdout);
    }
    logDebug("VDP DMA exec: code=%02X reg1=%02X reg23=%02X type=%u len=%u src=%06X dst=%04X pc=%06X",
             code_, reg_[1], reg_[23], type, length, dmaSource, dest,
             bus_ && bus_->cpuState() ? bus_->cpuState()->pc : 0);
    if (type == 2) {
        // Fill DMA: defer until the next VDP access so a data-port write
        // issued right after the trigger (the byte Sonic's ClearVRAM writes
        // next) becomes the fill byte, as on hardware.
        pendingFill_ = true;
        pendingFillLen_ = length;
        pendingFillDest_ = dest;
        pendingFillSourceReg_ = sourceReg;
        pendingFillCode_ = static_cast<u8>(code_ & 0x0F);
        return;
    }
    switch (type) {
    case 0:
    case 1:
        dmaFrom68k(dmaSource, length, dest);
        // 68k-to-VDP DMA owns the bus: on hardware the 68000 is halted for
        // the whole transfer (one bus read plus the VDP write per word,
        // ~4 cycles/word; Kega Fusion charges effectively nothing, which
        // its HInt-counted test ROM shows as a 1-2 line delta for a
        // 1024-word DMA). Charge the halt to the CPU clock so slice
        // budgets, raster polling and VBlank phase advance like the real
        // bus arbitration instead of the transfer being free. Fill/copy
        // DMA (types 2/3) run in the background and do not halt the CPU
        // (only their busy windows are modelled).
        if (M68KState* st = (bus_ && bus_->cpuState()) ? bus_->cpuState() : nullptr)
            st->cycles += static_cast<u32>(length) * 4u;
        break;
    case 3:
        dmaCopy(sourceReg & 0xFFFF, length, dest);
        // VRAM copy runs in the background on hardware; keep the busy bit
        // asserted for the transfer duration so guest poll loops that
        // wait for completion advance guest time like the real thing.
        dmaBusyUntil_ = cpuCyclesNow(bus_) + static_cast<u64>(length) * 16;
        break;
    default:
        break;
    }
    if (std::getenv("MD_DMA_VRAM") && (code_ & 0x0F) == 0x01 && length >= 0x80 && dmaTrace_ < 200 && dest != 0xBC00) {
        ++dmaTrace_;
        u16 expect = bus_ ? bus_->read16Dma(dmaSource) : 0;
        u16 got = static_cast<u16>(readVramWord(dest));
        std::printf("VRAM DMA type=%u len=%u src=%06X dst=%04X first=%04X/%04X\n",
                    type, length, dmaSource, dest, expect, got);
        std::fflush(stdout);
    }
    // DMA source/length registers are advanced/zeroed by the hardware.
    reg_[19] = 0;
    reg_[20] = 0;
    u32 end = sourceReg + length;
    reg_[21] = static_cast<u8>(end);
    reg_[22] = static_cast<u8>(end >> 8);
    dmaBusy_ = false;
}

void Vdp::flushPendingFill() {
    if (!pendingFill_) return;
    pendingFill_ = false;
    dmaFill(pendingFillLen_, pendingFillDest_, fillValue_, pendingFillCode_);
    // The fill runs in the background on hardware while the 68000 keeps
    // executing; loaders poll status bit 1 for completion (Golden Axe's
    // chunk fills). Keep the bit asserted for the transfer duration at
    // the hardware rate (one word per 8 VDP cycles = ~12 68000 cycles)
    // instead of clearing it at the first poll. Kega Fusion applies fill
    // instantly (poll count zero on the test ROM), but the busy window
    // is what the polling loaders' phase converges to on hardware, and
    // Golden Axe I's stage-load chunk race depends on it.
    dmaBusyUntil_ = cpuCyclesNow(bus_) + static_cast<u64>(pendingFillLen_) * 12;
    // DMA source/length registers are advanced/zeroed by the hardware.
    reg_[19] = 0;
    reg_[20] = 0;
    u32 end = pendingFillSourceReg_ + pendingFillLen_;
    reg_[21] = static_cast<u8>(end);
    reg_[22] = static_cast<u8>(end >> 8);
    dmaBusy_ = false;
}

void Vdp::dmaFrom68k(u32 source, u32 length, u32 dest) {
    if (!bus_) return;
    u32 addr = dest;
    for (u32 i = 0; i < length; ++i) {
        u16 w = bus_->read16Dma(source + i * 2);
        switch (code_ & 0x0F) {
        case 0x03: cramWrite(addr, w); break;
        case 0x05: vsramWrite(addr, w); break;
        default: vramWriteWord(addr, w); break;
        }
        addr += reg_[15];
    }
    address_ = static_cast<u16>(addr);
}

void Vdp::dmaFill(u32 length, u32 dest, u16 value, u8 destCode) {
    // Fill DMA replicates the last byte written to the data port into both
    // halves of every word.
    u8 b = static_cast<u8>(value & 0xFF);
    u16 w = static_cast<u16>((b << 8) | b);
    u32 addr = dest;
    for (u32 i = 0; i < length; ++i) {
        switch (destCode & 0x0F) {
        case 0x03: cramWrite(addr, w); break;
        case 0x05: vsramWrite(addr, w); break;
        default: vramWriteWord(addr, w); break;
        }
        addr += reg_[15];
    }
    address_ = static_cast<u16>(addr);
}

void Vdp::dmaCopy(u32 source, u32 length, u32 dest) {
    // Hardware VRAM copy DMA is a byte transfer, not a word transfer:
    // regs 19/20 count bytes (zero = 65536), the source address advances
    // by one byte per step, and the destination advances by register 15
    // (games set inc=1 for contiguous copy-DMA blocks). F-15 Strike
    // Eagle II copies its 0xE00-byte page-A viewport with a word-based
    // emulation that advanced the destination by 1 byte per word, so the
    // source overlapped the destination and only a corrupted partial page
    // landed in VRAM; the cockpit page flip then alternated between a
    // clean and a garbage instrument panel. See Genesis Plus GX
    // vdp_dma_copy for the byte loop.
    u32 s = source & 0xFFFF;
    u32 d = dest & 0xFFFF;
    const u32 inc = reg_[15];
    for (u32 i = 0; i < length; ++i) {
        vram_[d & 0xFFFF] = vram_[s & 0xFFFF];
        s = (s + 1) & 0xFFFF;
        d = (d + inc) & 0xFFFF;
    }
    address_ = static_cast<u16>(d);
}

void Vdp::vramWriteWord(u32 addr, u16 value) {
    addr &= 0xFFFF;
    static const bool ntTraceEnabled = std::getenv("MD_NT") != nullptr;
    if (ntTraceEnabled && addr >= 0xC000 && value != 0) {
        const u32 pc = (bus_ && bus_->cpuState()) ? bus_->cpuState()->pc : 0;
        ++ntHist_[pc];
        if (ntTrace_ < 80) {
            ++ntTrace_;
            std::printf("VRAM write %04X = %04X pc=%06X\n", addr, value, pc);
            std::fflush(stdout);
        }
    }
    if (addr & 1) value = static_cast<u16>((value >> 8) | (value << 8));
    vram_[addr & 0xFFFE] = static_cast<u8>(value >> 8);
    vram_[(addr & 0xFFFE) + 1] = static_cast<u8>(value);
}

void Vdp::cramWrite(u32 addr, u16 value) {
    if (std::getenv("MD_TRACE_CRAM")) {
        const u32 pc = (bus_ && bus_->cpuState()) ? bus_->cpuState()->pc : 0;
        std::printf("CRAMWR f=%u pc=%06X addr=%04X val=%04X code=%02X\n",
                    frameCount_, pc, addr, value, code_);
        std::fflush(stdout);
    }
    u32 index = (addr >> 1) & 0x3F;
    u16 packed = static_cast<u16>(((value & 0x0E00) >> 3) | ((value & 0x00E0) >> 2) | ((value & 0x000E) >> 1));
    cram_[index] = packed;
}

void Vdp::vsramWrite(u32 addr, u16 value) {
    u32 index = (addr >> 1) & 0x3F;
    if (index < vsram_.size()) vsram_[index] = value & 0x7FF;
}

u32 Vdp::readVramWord(u32 addr) const {
    addr &= 0xFFFE;
    return static_cast<u32>(vram_[addr] << 8) | vram_[(addr + 1) & 0xFFFF];
}

u32 Vdp::readCram(u32 addr) const {
    u32 index = (addr >> 1) & 0x3F;
    u16 v = cram_[index];
    // Unpack internal BBBGGGRRR to the 68k bus format 0000BBB0GGG0RRR0.
    return static_cast<u32>(((v & 0x1C0) << 3) | ((v & 0x038) << 2) | ((v & 0x007) << 1)) & 0x0EEE;
}

u32 Vdp::readVsram(u32 addr) const {
    u32 index = (addr >> 1) & 0x3F;
    return index < vsram_.size() ? vsram_[index] : 0;
}

u16 Vdp::readHV() {
    // Free-running H/V counters. The V counter is exact at line granularity;
    // the H counter is derived from the 68000 cycle position inside the line
    // so that code polling individual H bits (raster synchronisation) makes
    // progress instead of spinning forever on a constant value.
    if (hvLatched_) return hvLatch_;
    u32 v = static_cast<u32>(line_);
    if (v > 0xEA) v -= 6; // documented NTSC wrap: EAh -> E5h
    v &= 0xFF;
    u32 h = 0xE0;
    const M68KState* st = (bus_ && bus_->cpuState()) ? bus_->cpuState() : nullptr;
    if (st) {
        const u32 lines = (displayHeight() > kActiveLinesNtsc) ? kLinesPerFramePal : kLinesPerFrameNtsc;
        const u32 lineStart = static_cast<u32>((static_cast<u64>(kM68kFrameCycles) * static_cast<u32>(line_)) / lines);
        const u32 cyclesPerLine = kM68kFrameCycles / lines;
        const u32 inLine = st->cycles > lineStart ? st->cycles - lineStart : 0;
        h = (inLine * 342u) / (cyclesPerLine ? cyclesPerLine : 1u);
    }
    return static_cast<u16>(((v & 0xFF) << 8) | (h & 0xFF));
}

u16 Vdp::readStatus() { return readControl(); }

u16 Vdp::z80ReadData() { return readData(); }
void Vdp::z80WriteData(u16 value) { writeData(value); }
u16 Vdp::z80ReadControl() { return readControl(); }
void Vdp::z80WriteControl(u16 value) { writeControl(value); }

void Vdp::beginFrame() {
    frameCount_++;
    line_ = 0;
    // The HInt counter is not reset here: beginLine holds it at the
    // register-10 reload value across the inactive lines, so the
    // first expiry lands at a stable active line (reg10+1) each
    // frame regardless of the write the previous HInterrupt made.
    status_ &= static_cast<u16>(~0x08);
}

void Vdp::beginLine(int line) {
    line_ = line;
    int height = displayHeight();
    if (line >= height && line < (pal_ ? 313 : 262)) {
        status_ |= 0x08;
        if (line == height) {
            // The VBlank status flag (bit 7) asserts at VBlank whether or
            // not the interrupt itself is enabled; register 1 bit 5 only
            // gates delivery. Mega-Lo-Mania writes reg1=$14 (VInt off)
            // during init and then polls bit 7 for the first VBlank, so
            // gating the flag on the enable bit hangs its boot forever.
            status_ |= 0x80;
            // The Z80 /INT line follows the VBlank edge directly: reg1
            // bit 5 enables the 68000 IRQ6 only. Championship Pro-Am's
            // sound driver clears its mailbox in the Z80 VBlank handler
            // while the 68k runs with VInt disabled (reg1=$44); gating
            // the Z80 edge on bit 5 deadlocked the pre-race load
            // forever (Kega Fusion proceeds).
            z80VintPending_ = true;
            if (reg_[1] & 0x20) vintPending_ = true;
        }
    } else {
        status_ &= static_cast<u16>(~0x08);
    }
    // H-counter reload behaviour (MacDonald, verified on hardware;
    // BlastEM implements the same model): the counter is loaded from
    // register 10 at line zero, at every expiry, and on every
    // inactive (VBlank/border) line. It is NOT loaded when register
    // 10 is written, so a handler that stores a new period still
    // gets one more expiry on the already-loaded value.
    //
    // Holding the counter at the reload value through the inactive
    // lines (instead of letting it decrement through VBlank and
    // re-anchoring once) keeps the first HInterrupt of the frame at
    // a stable active line. 3 Ninjas Kick Back arms reg10=$0D in its
    // VBlank handler and restores the display enable in that first
    // HInterrupt: with a free-running counter through VBlank the
    // $FF the handler writes on entry let the phase drift by the
    // frame-length remainder every frame, so the picture blanked
    // for a varying number of top lines (stage scenery showing
    // above the HUD on some frames instead of the backdrop band
    // Kega Fusion shows). The counter still runs on active lines
    // while the display is blanked by reg1 bit 6, so raster-timed
    // handlers during VRAM loads keep working.
    if (line >= height) {
        hintCounter_ = reg_[10];
    } else if (hintCounter_ == 0) {
        if (reg_[0] & 0x10) {
            hintPending_ = true;
        }
        hintCounter_ = reg_[10];
    } else {
        --hintCounter_;
    }
}

void Vdp::endLine() {}

void Vdp::endFrame() {
    vintPending_ = false;
    hintPending_ = false;
    z80VintPending_ = false;
}

u32 Vdp::paletteColor(u32 index) const {
    u16 c = cram_[(index & 0x3F)];
    u32 r = (c & 0x007) * 255 / 7;
    u32 g = ((c >> 3) & 0x007) * 255 / 7;
    u32 b = ((c >> 6) & 0x007) * 255 / 7;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

namespace {
inline u32 tilePixel(const u8* vram, u32 tileAddr, int x, int y, bool hflip, bool vflip, int tileH = 8) {
    int px = hflip ? 7 - x : x;
    int py = vflip ? (tileH - 1 - y) : y;
    u32 addr = (tileAddr + py * 4 + (px >> 1)) & 0xFFFF;
    u8 b = vram[addr];
    return (px & 1) ? (b & 0x0F) : (b >> 4);
}
} // namespace

int Vdp::renderLine(int line, u32* out) {
    flushPendingFill();
    const int width = displayWidth();
    static const bool winTrace = std::getenv("MD_WIN") != nullptr;
    static const bool cellTrace = std::getenv("MD_CELL") != nullptr;
    static const bool vdpTrace = std::getenv("MD_TRACE_VDP") != nullptr;
    if (winTrace && (line == 0 || line == 8 || line == 24 || line == 112) &&
        (frameCount_ % 120) == 0) {
        std::printf("win f=%u line=%d r17=%02X r18=%02X\n",
                    static_cast<unsigned>(frameCount_), line, reg_[17], reg_[18]);
        std::fflush(stdout);
    }
    if (line == 112 && vdpTrace && (frameCount_ % 30) == 0) {
        const u32 na = static_cast<u32>(reg_[2] & 0x38) << 10;
        const u32 nb = static_cast<u32>(reg_[4] & 0x07) << 13;
        std::printf("f=%u r1=%02X r2=%02X r3=%02X r4=%02X r5=%02X rB=%02X rC=%02X rD=%02X r10=%02X r11=%02X r12=%02X r13=%02X r15=%02X r17=%02X r18=%02X A@%04X=%04X B@%04X=%04X\n",
                    static_cast<unsigned>(frameCount_), reg_[1], reg_[2], reg_[3], reg_[4], reg_[5],
                    reg_[0x0B], reg_[0x0C], reg_[0x0D], reg_[0x10], reg_[0x11], reg_[0x12],
                    reg_[0x13], reg_[0x15], reg_[0x17], reg_[0x18],
                    na, static_cast<unsigned>(readVramWord(na)),
                    nb, static_cast<unsigned>(readVramWord(nb)));
        std::fflush(stdout);
    }
    if (line == 112 && vdpTrace && frameCount_ == 2658) {
        const u32 na = static_cast<u32>(reg_[2] & 0x38) << 10;
        const u32 nb = static_cast<u32>(reg_[4] & 0x07) << 13;
        const int row = 14;
        std::printf("A row%d:", row);
        for (int c = 0; c < 41; ++c)
            std::printf(" %04X", static_cast<unsigned>(readVramWord(na + (row * 64 + c) * 2)));
        std::printf("\nB row%d:", row);
        for (int c = 0; c < 41; ++c)
            std::printf(" %04X", static_cast<unsigned>(readVramWord(nb + (row * 64 + c) * 2)));
        std::printf("\n");
        std::fflush(stdout);
    }
    u32 palette[64];
    for (u32 i = 0; i < 64; ++i) palette[i] = paletteColor(i);
    auto halfColor = [](u32 c) -> u32 {
        u32 r = ((c >> 16) & 0xFF) >> 1;
        u32 g = ((c >> 8) & 0xFF) >> 1;
        u32 b = (c & 0xFF) >> 1;
        return 0xFF000000u | (r << 16) | (g << 8) | b;
    };
    auto doubleColor = [](u32 c) -> u32 {
        u32 r = std::min(0xFFu, ((c >> 16) & 0xFF) << 1);
        u32 g = std::min(0xFFu, ((c >> 8) & 0xFF) << 1);
        u32 b = std::min(0xFFu, (c & 0xFF) << 1);
        return 0xFF000000u | (r << 16) | (g << 8) | b;
    };
    const bool shadowHighlight = (reg_[12] & 0x08) != 0;
    const u32 backdrop = palette[reg_[7] & 0x3F];
    for (int i = 0; i < 320; ++i) out[i] = backdrop;
    if (!displayEnabled()) return width;

    const int xoff = (width == 320) ? 0 : 32;
    // Interlace double-resolution (register $0C bits 2-1 == 3, used by
    // Sonic 2's two-player/attract split screen): the VDP runs at double
    // vertical resolution with 8x16 tiles and displays one field per
    // frame. We render a single field (even logical lines) into the
    // 224-line framebuffer, matching the squished presentation of
    // reference emulators: logical line = 2 * output line, tile height
    // 16 px, plane pixel heights doubled. Scroll values and sprite Y
    // positions are in logical (doubled) pixels; the HScroll table is
    // indexed by output line.
    const bool interlace2 = ((reg_[12] >> 1) & 0x03) == 3;
    const int tileH = interlace2 ? 16 : 8;
    const int tileShift = interlace2 ? 4 : 3;
    const int logicalLine = interlace2 ? line * 2 : line;
    const bool skipA = std::getenv("MD_NO_PLANE_A") != nullptr;
    const bool skipB = std::getenv("MD_NO_PLANE_B") != nullptr;
    const bool force32 = std::getenv("MD_TEST_PLANE32") != nullptr;
    u32 forceW = 0, forceH = 0;
    if (const char* e = std::getenv("MD_PW")) forceW = static_cast<u32>(std::atoi(e));
    if (const char* e = std::getenv("MD_PH")) forceH = static_cast<u32>(std::atoi(e));
    const u32 planeAW = forceW ? forceW : (force32 ? 32 : ((reg_[16] & 0x03) == 1 ? 64 : ((reg_[16] & 0x03) == 3 ? 128 : 32)));
    const u32 planeAH = forceH ? forceH : (force32 ? 32 : ((reg_[16] & 0x30) == 0x10 ? 64 : ((reg_[16] & 0x30) == 0x30 ? 128 : 32)));
    // Register $10 (VSZ bits5-4, HSZ bits1-0) sets the size for BOTH
    // planes; there are no per-plane size fields on the 315-5313. Sonic 2
    // sets $01 (64x32 for both planes) in 1P and in the split-screen
    // attract demo.
    const u32 planeBW = planeAW;
    const u32 planeBH = planeAH;
    const u32 nameA = static_cast<u32>(reg_[2] & 0x38) << 10;
    const u32 nameB = static_cast<u32>(reg_[4] & 0x07) << 13;
    // Window nametable base: register 3 bits 5-1 are A15-A11. In H40
    // mode A11 is forced to zero (the table is 4 KB aligned); in H32
    // mode the table is 2 KB aligned, so bit 1 survives.
    const u32 nameW = static_cast<u32>(reg_[3] & ((width == 320) ? 0x3C : 0x3E)) << 10;
    // The window nametable is fixed-size, independent of the plane
    // sizes: 32x32 cells in H32 mode, 64x32 in H40 mode. Fetching it
    // with a 64-cell stride in H32 (3 Ninjas Kick Back's HUD) reads
    // rows from twice as far into VRAM, so every window row below the
    // first shows the wrong tiles and the rows it counted as later
    // rows land on tile-pattern data stored after the table.
    const int winStride = (width == 320) ? 64 : 32;
    const u32 hscrollBase = static_cast<u32>(reg_[13] & 0x3F) << 10;
    const u32 satBase = static_cast<u32>(reg_[5] & 0x7F) << 9;

    // Horizontal scroll mode lives in register $0B bits 1-0:
    // 00 full screen, 01 every eight lines, 10 every tile, 11 every line.
    const u8 hscrollMode = static_cast<u8>(reg_[11] & 0x03);
    auto hscrollAt = [&](int ln, int plane) -> int {
        u32 index = 0;
        switch (hscrollMode) {
        case 1: index = static_cast<u32>(ln & 7); break;
        case 2: index = static_cast<u32>(ln & ~7); break;
        case 3: index = static_cast<u32>(ln & 0xFF); break;
        default: break;
        }
        u32 addr = hscrollBase + index * 4 + static_cast<u32>(plane) * 2;
        u16 v = static_cast<u16>(readVramWord(addr));
        int s = v & 0x3FF;
        if (s & 0x200) s |= ~0x3FF;
        return s;
    };
    // VSRAM is interleaved per plane: word 0 = plane A, word 1 = plane B for
    // full-screen scroll, or (column * 2 + plane) for 2-cell column scroll.
    auto vscrollAt = [&](int column, int plane) -> int {
        u32 idx;
        if (reg_[11] & 0x04) {
            idx = static_cast<u32>(((column >> 4) & 0x1F) * 2 + (plane & 1));
        } else {
            idx = static_cast<u32>(plane & 1);
        }
        if (idx >= vsram_.size()) idx = 0;
        int s = vsram_[idx] & 0x3FF;
        if (s & 0x200) s |= ~0x3FF;
        return s;
    };

    const bool columnVScroll = (reg_[11] & 0x04) != 0;
    const int vsA0 = vscrollAt(0, 0);
    const int vsB0 = vscrollAt(0, 1);
    if (std::getenv("MD_LINE_TRACE") && (frameCount_ % 60) == 0 && (line % 8) == 0) {
        std::printf("LT f=%u line=%d r2=%02X r4=%02X r16=%02X rB=%02X vsA=%d vsB=%d vsram=%03X,%03X,%03X,%03X hsA=%d hsB=%d A=%04X B=%04X wyA=%d wyB=%d r12=%02X\n",
                    frameCount_, line, reg_[2], reg_[4], reg_[16], reg_[11], vsA0, vsB0,
                    vsram_[0], vsram_[1], vsram_[2], vsram_[3], hscrollAt(line, 0), hscrollAt(line, 1), nameA, nameB,
                    (logicalLine + vsA0) & (static_cast<int>(planeAH) * tileH - 1),
                    (logicalLine + vsB0) & (static_cast<int>(planeBH) * tileH - 1), reg_[12]);
        std::fflush(stdout);
        if (line == 0 || line == 112) {
            int link2 = 0;
            std::printf(" SAT@%d:", line);
            for (int i = 0; i < 40; ++i) {
                u32 sa = (satBase + link2 * 8) & 0xFFFF;
                u16 sy = static_cast<u16>(readVramWord(sa));
                u16 raw = static_cast<u16>(readVramWord(sa + 2));
                u16 fl = static_cast<u16>(readVramWord(sa + 4));
                u16 xw = static_cast<u16>(readVramWord(sa + 6));
                std::printf(" [#%d Y=%d sz=%02X fl=%04X X=%d]", link2, sy & 0x3FF, raw >> 8, fl, xw & 0x1FF);
                link2 = raw & 0x7F;
                if (link2 == 0) break;
            }
            std::printf("\n");
            std::fflush(stdout);
        }
    }

    u32 planeColor[320];
    int planePrio[320];
    bool planeHalf[320];
    bool blockNormal[320];
    for (int i = 0; i < 320; ++i) {
        planeColor[i] = backdrop;
        planePrio[i] = -1;
        planeHalf[i] = false;
        blockNormal[i] = false;
    }

    // Window position registers 17/18 (MacDonald, verified on
    // hardware): the horizontal field is in 2-cell (16px) units and
    // the vertical field in 8-line units. The direction bit selects
    // which side of the boundary the window occupies: RIGHT=0 shows
    // columns [0, WHP*16), RIGHT=1 shows [WHP*16, width); DOWN=0
    // shows lines [0, WVP*8), DOWN=1 shows [WVP*8, bottom). A pixel
    // is in the window when either axis test passes, and a zero
    // field with the direction bit set therefore selects the whole
    // axis, while a zero field with it clear selects nothing (the
    // usual "window disabled" setting). The previous formulas
    // measured DOWN/RIGHT windows back from the far edge, which
    // misplaced every bottom/right window.
    const int winHpx = (reg_[17] & 0x1F) * 16;
    const bool winRight = (reg_[17] & 0x80) != 0;
    const int winVBoundary = (reg_[18] & 0x1F) * tileH;
    const bool winDown = (reg_[18] & 0x80) != 0;

    for (int sx = 0; sx < width; ++sx) {
        const bool hInside = winRight ? (sx >= winHpx) : (sx < winHpx);
        const bool vInside = winDown ? (logicalLine >= winVBoundary) : (logicalLine < winVBoundary);
        const bool inWindow = hInside || vInside;
        // The window plane replaces plane A inside its region (MacDonald;
        // confirmed against Fusion with Dick Tracy: its window nametable
        // shares VRAM with scrolled plane-A rows, and showing plane A
        // through transparent window cells painted a duplicate HUD shifted
        // by hscroll). Outside the window plane A is fetched normally; inside
        // it only the window nametable contributes, and a transparent window
        // pixel falls through to plane B, sprites and the backdrop.
        u16 cell = 0;
        u32 pix = 0;
        bool windowWon = false;
        if (inWindow) {
            const int wxW = sx & static_cast<int>(winStride * 8 - 1);
            const int wyW = logicalLine & static_cast<int>(32 * tileH - 1);
            u16 wcell = static_cast<u16>(readVramWord((nameW + ((wyW >> tileShift) * winStride + (wxW >> 3)) * 2) & 0xFFFF));
            cell = wcell;
            pix = tilePixel(vram_.data(), (cell & 0x7FF) * tileH * 4, wxW & 7, wyW & (tileH - 1),
                            (cell & 0x0800) != 0, (cell & 0x1000) != 0, tileH);
            windowWon = pix != 0;
        } else {
            const int hsA = hscrollAt(line, 0);
            const int vsA = columnVScroll ? vscrollAt(sx, 0) : vsA0;
            const int wxA = (sx - hsA) & static_cast<int>(planeAW * 8 - 1);
            const int wyA = (logicalLine + vsA) & static_cast<int>(planeAH * tileH - 1);
            cell = static_cast<u16>(readVramWord((nameA + ((wyA >> tileShift) * planeAW + (wxA >> 3)) * 2) & 0xFFFF));
            pix = tilePixel(vram_.data(), (cell & 0x7FF) * tileH * 4, wxA & 7, wyA & (tileH - 1),
                            (cell & 0x0800) != 0, (cell & 0x1000) != 0, tileH);
        }
        if (pix && !skipA) {
            const int palIdx = ((cell >> 13) & 3) * 16 + static_cast<int>(pix);
            const bool exempt = palIdx == 0x0E || palIdx == 0x1E || palIdx == 0x2E;
            const bool normal = !shadowHighlight || (cell & 0x8000) || exempt;
            planeColor[sx] = normal ? palette[palIdx] : halfColor(palette[palIdx]);
            planeHalf[sx] = !normal;
            // VDP priority ladder (low to high): B low, A low, sprite
            // low, window low, B high, A high, sprite high, window
            // high. The window is its own tier on both sides of the
            // sprite tiers, not a plain replacement of plane A.
            planePrio[sx] = windowWon ? ((cell & 0x8000) ? 7 : 3) : ((cell & 0x8000) ? 5 : 1);
        }
        if (shadowHighlight && (cell & 0x8000)) blockNormal[sx] = true;
        if (cellTrace && line == 112 && (sx % 8) == 0 && sx >= 192 && sx <= 208 &&
            (frameCount_ % 60) == 1) {
            std::printf("cell line112 sx=%d r2=%02X r4=%02X cellA=%04X tile=%03X\n",
                        sx, reg_[2], reg_[4], cell, cell & 0x7FF);
            std::fflush(stdout);
        }

        if (skipB) continue;

        int bwx = (sx - hscrollAt(line, 1)) & static_cast<int>(planeBW * 8 - 1);
        int bwy = (logicalLine + (columnVScroll ? vscrollAt(sx, 1) : vsB0)) & static_cast<int>(planeBH * tileH - 1);
        u16 bcell = static_cast<u16>(readVramWord((nameB + ((bwy >> tileShift) * planeBW + (bwx >> 3)) * 2) & 0xFFFF));
        u32 bpix = tilePixel(vram_.data(), (bcell & 0x7FF) * tileH * 4, bwx & 7, bwy & (tileH - 1),
                             (bcell & 0x0800) != 0, (bcell & 0x1000) != 0, tileH);
        if (bpix) {
            int p = (bcell & 0x8000) ? 4 : 0;
            if (p > planePrio[sx]) {
                const int palIdx = ((bcell >> 13) & 3) * 16 + static_cast<int>(bpix);
                const bool exempt = palIdx == 0x0E || palIdx == 0x1E || palIdx == 0x2E;
                const bool normal = !shadowHighlight || (bcell & 0x8000) || blockNormal[sx] || exempt;
                planeColor[sx] = normal ? palette[palIdx] : halfColor(palette[palIdx]);
                planeHalf[sx] = !normal;
                planePrio[sx] = p;
            }
        }
        if (shadowHighlight && (bcell & 0x8000)) blockNormal[sx] = true;
    }

    if (shadowHighlight) {
        for (int sx = 0; sx < width; ++sx) {
            // Backdrop is halved unless a high-priority tile covers the block.
            if (planePrio[sx] < 0 && !blockNormal[sx]) {
                planeColor[sx] = halfColor(planeColor[sx]);
                planeHalf[sx] = true;
            }
        }
    }

    u32 spriteColor[320]{};
    int spritePrio[320];
    u8 spriteOp[320]{};
    bool spriteAny[320]{};
    for (int i = 0; i < 320; ++i) spritePrio[i] = -1;

    const bool noSprites = std::getenv("MD_NO_SPRITES") != nullptr;
    // satBase is (reg5 & 0x7F) << 9, so it tops out at $FE00 and the
    // 64-entry table always fits in VRAM. The old `satBase < 0xFC00`
    // guard excluded tables at $FC00/$FE00 entirely: Art of Fighting
    // keeps its SAT at $FC00, so no fighter/projectile sprite was
    // ever drawn even though SAT/VRAM were correct.
    if (!noSprites) {
        struct SpriteEntry {
            int left, top, w, h;
            u16 flags, ssize;
        };
        SpriteEntry sprites[80];
        int spriteCount = 0;
        int link = 0;
        // Hardware: up to 80 sprites on screen (64 in H32). The per-line
        // limits (20/16 sprites and 320/256 pixels) are enforced below.
        const int maxSprites = (width == 320) ? 80 : 64;
        for (int i = 0; i < 80 && spriteCount < maxSprites; ++i) {
            u32 sa = (satBase + link * 8) & 0xFFFF;
            u16 sy = static_cast<u16>(readVramWord(sa));
            u16 raw = static_cast<u16>(readVramWord(sa + 2));
            u16 flags = static_cast<u16>(readVramWord(sa + 4));
            u16 xword = static_cast<u16>(readVramWord(sa + 6));
            // SAT entry +2 is the size byte, +3 is the link byte (low byte of
            // the word). Treating them the other way round breaks the whole
            // sprite chain and the sprite sizes.
            const u8 sizeByte = static_cast<u8>(raw >> 8);
            SpriteEntry e;
            // Sprite Y is a 10-bit field offset by +128 (or +256 in
            // interlace double-resolution, where Y is in doubled
            // logical pixels). Verified against Kega Fusion's Sonic 2
            // attract-mode HUD/player sprite positions.
            e.top = static_cast<int>(sy & 0x3FF) - (interlace2 ? 256 : 128);
            e.left = static_cast<int>(xword & 0x1FF) - 128;
            e.w = (((sizeByte >> 2) & 3) + 1) * 8;
            e.h = ((sizeByte & 3) + 1) * tileH;
            // The tile index, palette, priority and flip flags all live in the
            // +4 word; +6 only holds the X coordinate.
            e.flags = flags;
            e.ssize = sizeByte;
            sprites[spriteCount++] = e;
            link = raw & 0x7F;
            if (link == 0) break;
        }

        const int maxSpritesPerLine = (width == 320) ? 20 : 16;
        const int maxPixelsPerLine = (width == 320) ? 320 : 256;
        int lineSprites = 0;
        int linePixels = 0;
        for (int i = 0; i < spriteCount; ++i) {
            const SpriteEntry& e = sprites[i];
            if (logicalLine < e.top || logicalLine >= e.top + e.h) continue;
            if (e.left >= width || e.left + e.w <= 0) continue;
            if (lineSprites >= maxSpritesPerLine) break;
            ++lineSprites;
            int py = logicalLine - e.top;
            const int wt = ((e.ssize >> 2) & 3) + 1;
            const int ht = (e.ssize & 3) + 1;
            bool hf = (e.flags & 0x0800) != 0, vf = (e.flags & 0x1000) != 0;
            int tileY = py >> tileShift;
            if (vf) tileY = ht - 1 - tileY;
            if (linePixels >= maxPixelsPerLine) break;
            for (int px = 0; px < e.w; ++px) {
                int sx = e.left + px;
                if (sx < 0 || sx >= width) continue;
                if (spriteAny[sx]) continue; // earlier sprite wins
                int tileX = px >> 3;
                if (hf) tileX = wt - 1 - tileX;
                // Sprite tiles are stored first vertically, then horizontally.
                const u16 tileBase = e.flags & 0x7FF;
                u32 tileAddr = (tileBase + tileX * ht + tileY) * tileH * 4;
                u32 spix = tilePixel(vram_.data(), tileAddr, px & 7, py & (tileH - 1), hf, vf, tileH);
                if (!spix) continue;
                if (linePixels >= maxPixelsPerLine) break;
                ++linePixels;
                const int palLine = static_cast<int>((e.flags >> 13) & 3);
                const int palIdx = palLine * 16 + static_cast<int>(spix);
                const int prio = (e.flags & 0x8000) ? 6 : 2;
                if (shadowHighlight && palLine == 3 && (spix == 14 || spix == 15)) {
                    // 3Eh/3Fh are shadow/highlight operator pixels only while the
                    // mode is enabled. With S/TE clear they are ordinary palette 3
                    // colours and have to be drawn normally, otherwise sprites that
                    // use them simply disappear.
                    spriteOp[sx] = (spix == 14) ? 1 : 2;
                    spritePrio[sx] = prio;
                } else {
                    const bool exempt = palIdx == 0x0E || palIdx == 0x1E || palIdx == 0x2E;
                    const bool normal = !shadowHighlight || (e.flags & 0x8000) ||
                        blockNormal[sx] || exempt;
                    spriteColor[sx] = normal ? palette[palIdx] : halfColor(palette[palIdx]);
                    spritePrio[sx] = prio;
                }
                spriteAny[sx] = true;
            }
        }
    }

    for (int sx = 0; sx < width; ++sx) {
        u32 color = planeColor[sx];
        if (spritePrio[sx] > planePrio[sx]) {
            if (spriteOp[sx] == 1) {
                // 3Eh: highlight the underlying pixel. A shadowed pixel becomes
                // normal, a normal pixel becomes bright (the sprite itself is
                // not drawn).
                color = doubleColor(color);
            } else if (spriteOp[sx] == 2) {
                // 3Fh: shadow the underlying pixel. Shadow + shadow stays
                // shadow; it is not darkened twice.
                if (!planeHalf[sx]) color = halfColor(color);
            } else if (spriteColor[sx]) {
                color = spriteColor[sx];
            }
        }
        out[xoff + sx] = color;
    }
    return width;
}
} // namespace RetroRecomp
