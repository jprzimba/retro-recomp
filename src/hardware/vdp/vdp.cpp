#include "hardware/vdp/vdp.h"
#include "hardware/memory/bus.h"
#include "recompiler/m68k/state.h"
#include "common/log.h"
#include <algorithm>
#include <cmath>

namespace md {

Vdp::Vdp() { reset(false); }

void Vdp::reset(bool pal) {
    vram_.fill(0);
    cram_.fill(0);
    vsram_.fill(0);
    reg_.fill(0);
    address_ = 0; code_ = 0; controlLatch_ = false;
    status_ = pal ? 1 : 0;
    hvLatch_ = 0; hvLatched_ = false;
    pal_ = pal;
    vintPending_ = false; hintPending_ = false;
    line_ = 0; hintCounter_ = 0; dmaBusy_ = false;
    fillValue_ = 0; frameCount_ = 0;
    dmaTransfers_ = 0; dmaBytes_ = 0;
    controlWrites_ = 0; dataWrites_ = 0; vramWrites_ = 0; cramWrites_ = 0;
    vsramWrites_ = 0; registerWrites_ = 0; dmaRequests_ = 0; dmaRejected_ = 0;
    lastCode_ = 0;
    reg_[10] = 0xFF; // HInt disabled on power-up, matching hardware behavior.
}

int Vdp::displayHeight() const {
    // Mode 5: 224 or 240 lines. Register #1 bits 3/4 select the V28/V30 mode.
    return (reg_[1] & 0x08) ? 240 : 224;
}

u16 Vdp::readData() {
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
    address_ = static_cast<u16>(address_ + reg_[15]);
    return v;
}

void Vdp::writeData(u16 value) {
    ++dataWrites_;
    fillValue_ = static_cast<u8>(value);
    switch (code_ & 0x0F) {
    case 0x01: ++vramWrites_; vramWriteWord(address_, value); break;
    case 0x03: ++cramWrites_; cramWrite(address_, value); break;
    case 0x05: ++vsramWrites_; vsramWrite(address_, value); break;
    default: break;
    }
    address_ = static_cast<u16>(address_ + reg_[15]);
}

u16 Vdp::readControl() {
    u16 s = status_;
    if (!displayEnabled()) s |= 0x08;
    if (line_ >= displayHeight()) s |= 0x08;
    vintPending_ = false;
    hintPending_ = false;
    status_ &= static_cast<u16>(~0x80);
    return s;
}

void Vdp::writeControl(u16 value) {
    ++controlWrites_;
    if (controlWrites_ < 600) {
        logDebug("VDP ctrl %04X latch=%d addr=%04X code=%02X pc=%06X", value, controlLatch_ ? 1 : 0,
                 address_, code_, bus_ && bus_->cpuState() ? bus_->cpuState()->pc : 0);
    }
    if (!controlLatch_) {
        if ((value & 0xC000) == 0x8000) {
            writeRegister(static_cast<u8>((value >> 8) & 0x1F), static_cast<u8>(value & 0xFF));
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
        if ((reg_[1] & 0x10) || ((reg_[23] >> 6) == 2)) executeDma();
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
    if (index == 1) logDebug("VDP reg1 write: %02X -> %02X", old, value);
    if (index == 0) {
        // HInt enable / counter reload.
        if (!(value & 0x10)) hintPending_ = false;
        if (value & 0x10) hintCounter_ = reg_[10];
    } else if (index == 10) {
        hintCounter_ = value;
    } else if (index == 1 && (value & 0x20) && (old & 0x20) == 0) {
        // VInt enable: an interrupt is requested at the next VBlank.
    }
}

void Vdp::executeDma() {
    u32 length = static_cast<u32>(reg_[19]) | (static_cast<u32>(reg_[20]) << 8);
    if (length == 0) length = 0x10000;
    u8 type = reg_[23] >> 6;
    u32 source = (static_cast<u32>(reg_[21]) | (static_cast<u32>(reg_[22]) << 8) |
                  (static_cast<u32>(reg_[23] & 0x7F) << 16));
    // The source register is 23-bit; the high nibble of register 23 selects
    // the 68k bus region. Work RAM lives at 0xFF0000 and is addressed by the
    // low 16 bits for RAM-region DMA transfers.
    u32 region = (reg_[23] >> 4) & 0x0F;
    u32 dmaSource = source;
    if (region >= 4 && region <= 7) {
        if (region == 5) dmaSource = 0xA00000 | (source & 0xFFFF);
        else dmaSource = 0xFF0000 | (source & 0xFFFF);
    } else {
        dmaSource = source & 0x3FFFFF;
    }
    u32 dest = address_;
    dmaBusy_ = true;
    dmaTransfers_++;
    dmaBytes_ += length * 2;
    logDebug("VDP DMA exec: code=%02X reg23=%02X type=%u len=%u src=%06X dst=%04X", code_, reg_[23], type, length, source, dest);
    switch (type) {
    case 0: case 1:
        dmaFrom68k(dmaSource, length, dest);
        break;
    case 2:
        dmaFill(length, dest, fillValue_);
        break;
    case 3:
        dmaCopy(source & 0xFFFF, length, dest);
        break;
    default:
        break;
    }
    // DMA source/length registers are advanced/zeroed by the hardware.
    reg_[19] = 0;
    reg_[20] = 0;
    u32 end = source + length;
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

void Vdp::dmaFill(u32 length, u32 dest, u16 value) {
    u8 hi = static_cast<u8>(value >> 8);
    u8 lo = static_cast<u8>(value);
    u32 addr = dest;
    for (u32 i = 0; i < length; ++i) {
        u16 w = (i == 0) ? static_cast<u16>((value >> 8) | (value << 8)) : static_cast<u16>((lo << 8) | hi);
        switch (code_ & 0x0F) {
        case 0x03: cramWrite(addr, w); break;
        case 0x05: vsramWrite(addr, w); break;
        default: vramWriteWord(addr, w); break;
        }
        addr += reg_[15];
    }
    address_ = static_cast<u16>(addr);
}

void Vdp::dmaCopy(u32 source, u32 length, u32 dest) {
    u32 addr = dest;
    for (u32 i = 0; i < length; ++i) {
        u16 w = static_cast<u16>(readVramWord(source + i * 2));
        switch (code_ & 0x0F) {
        case 0x03: cramWrite(addr, w); break;
        case 0x05: vsramWrite(addr, w); break;
        default: vramWriteWord(addr, w); break;
        }
        addr += reg_[15];
    }
    address_ = static_cast<u16>(addr);
}

void Vdp::vramWriteWord(u32 addr, u16 value) {
    addr &= 0xFFFF;
    if (addr & 1) value = static_cast<u16>((value >> 8) | (value << 8));
    vram_[addr & 0xFFFE] = static_cast<u8>(value >> 8);
    vram_[(addr & 0xFFFE) + 1] = static_cast<u8>(value);
}

void Vdp::cramWrite(u32 addr, u16 value) {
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
    // Approximate free-running H/V counters. The vertical counter is exact at
    // line granularity; the horizontal value is a stable approximation.
    if (hvLatched_) return hvLatch_;
    u32 v = static_cast<u32>(line_);
    return static_cast<u16>((v << 8) | 0xE0);
}

u16 Vdp::readStatus() { return readControl(); }

u16 Vdp::z80ReadData() { return readData(); }
void Vdp::z80WriteData(u16 value) { writeData(value); }
u16 Vdp::z80ReadControl() { return readControl(); }
void Vdp::z80WriteControl(u16 value) { writeControl(value); }

void Vdp::beginFrame() {
    frameCount_++;
    line_ = 0;
    hintCounter_ = reg_[10];
    status_ &= static_cast<u16>(~0x08);
}

void Vdp::beginLine(int line) {
    line_ = line;
    int height = displayHeight();
    if (line >= height && line < (pal_ ? 313 : 262)) {
        status_ |= 0x08;
        if (line == height) {
            if (reg_[1] & 0x20) {
                vintPending_ = true;
                status_ |= 0x80;
            }
        }
    } else {
        status_ &= static_cast<u16>(~0x08);
    }
    if (displayEnabled() && line < height) {
        // HInt counter mode: reload reg10, decrement each line, interrupt at 0.
        if (hintCounter_ == 0) {
            if (reg_[0] & 0x10) {
                hintPending_ = true;
            }
            hintCounter_ = reg_[10];
        } else {
            --hintCounter_;
        }
    }
}

void Vdp::endLine() {}

void Vdp::endFrame() {
    vintPending_ = false;
    hintPending_ = false;
}

u32 Vdp::paletteColor(u32 index) const {
    u16 c = cram_[(index & 0x3F)];
    u32 r = (c & 0x007) * 255 / 7;
    u32 g = ((c >> 3) & 0x007) * 255 / 7;
    u32 b = ((c >> 6) & 0x007) * 255 / 7;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

namespace {
inline u32 tilePixel(const u8* vram, u32 tileAddr, int x, int y, bool hflip, bool vflip) {
    int px = hflip ? 7 - x : x;
    int py = vflip ? 7 - y : y;
    u32 addr = (tileAddr + py * 4 + (px >> 1)) & 0xFFFF;
    u8 b = vram[addr];
    return (px & 1) ? (b & 0x0F) : (b >> 4);
}
} // namespace

int Vdp::renderLine(int line, u32* out) {
    const int width = displayWidth();
    const u32 backdrop = paletteColor(reg_[7] & 0x3F);
    for (int i = 0; i < 320; ++i) out[i] = backdrop;
    if (!displayEnabled()) {
        return width;
    }
    const int xoff = (width == 320) ? 0 : 32;

    const u32 planeAW = (reg_[16] & 0x03) == 1 ? 64 : ((reg_[16] & 0x03) == 3 ? 128 : 32);
    const u32 planeAH = (reg_[16] & 0x30) == 0x10 ? 64 : ((reg_[16] & 0x30) == 0x30 ? 128 : 32);
    const u32 planeBW = (reg_[16] & 0x04) ? 64 : 32; // reg16 only affects plane B width in some docs; keep A/B same
    const u32 planeBH = (reg_[16] & 0x20) ? 64 : 32;
    (void)planeBW; (void)planeBH;
    const u32 nameA = static_cast<u32>(reg_[2] & 0x38) << 10;
    const u32 nameB = static_cast<u32>(reg_[4] & 0x07) << 13;
    const u32 nameW = static_cast<u32>(reg_[3] & 0x3C) << 10;
    const u32 hscrollBase = static_cast<u32>(reg_[13] & 0x3F) << 10;
    const u32 satBase = static_cast<u32>(reg_[5] & 0x7F) << 9;

    auto hscrollAt = [&](int ln) -> int {
        u32 addr = hscrollBase;
        if (!(reg_[11] & 0x08)) addr += static_cast<u32>(ln & 7) * 4;
        u16 v = static_cast<u16>(readVramWord(addr));
        int s = v & 0x3FF;
        if (s & 0x200) s |= ~0x3FF;
        return s;
    };

    // Vertical scroll: full-screen by default, per-column in 2-cell mode.
    auto vscrollAt = [&](int column) -> int {
        u32 idx = 0;
        if (reg_[11] & 0x04) idx = static_cast<u32>((column >> 4) & 0x1F);
        if (idx >= vsram_.size()) idx = 0;
        int s = vsram_[idx] & 0x3FF;
        if (s & 0x200) s |= ~0x3FF;
        return s;
    };

    const int hsA = hscrollAt(line);
    const int hsB = hscrollAt(line + 2); // plane B table is offset by two entries
    const int vsA = vscrollAt(0);
    const int vsB = vsA;

    const bool windowEnabledH = true;
    int winH = (reg_[17] & 0x1F) * 2;
    bool winRight = (reg_[17] & 0x80) != 0;
    int winV = (reg_[18] & 0x1F) * 8;
    bool winBottom = (reg_[18] & 0x80) != 0;

    // Pixel candidate selection. 3 = highest priority.
    for (int sx = 0; sx < width; ++sx) {
        int screenX = sx;
        // Window plane replaces plane A inside the window region.
        bool inWindow = false;
        if (winH || winV) {
            bool hInside = winRight ? (screenX >= width - winH) : (screenX < winH);
            bool vInside = winBottom ? (line >= displayHeight() - winV) : (line < winV);
            inWindow = (winH && hInside) || (winV && vInside);
        }
        const u32 nameBase = inWindow ? nameW : nameA;
        const u32 pwidth = inWindow ? 64 : planeAW;
        const u32 pheight = inWindow ? 32 : planeAH;
        const int hs = inWindow ? 0 : hsA;
        const int vs = inWindow ? 0 : vsA;
        int wx = (screenX - hs) & static_cast<int>(pwidth * 8 - 1);
        int wy = (line + vs) & static_cast<int>(pheight * 8 - 1);
        u32 cellAddr = (nameBase + ((wy >> 3) * pwidth + (wx >> 3)) * 2) & 0xFFFF;
        u16 cell = static_cast<u16>(readVramWord(cellAddr));
        u32 tile = cell & 0x7FF;
        bool hflip = (cell & 0x0800) != 0;
        bool vflip = (cell & 0x1000) != 0;
        u32 pal = (cell >> 13) & 3;
        bool prio = (cell & 0x8000) != 0;
        u32 pix = tilePixel(vram_.data(), tile * 32, wx & 7, wy & 7, hflip, vflip);
        u32 colorA = pix ? paletteColor(pal * 16 + pix) : 0;
        int prioA = pix ? (prio ? 2 : 0) : -1;

        int bwx = (screenX - hsB) & static_cast<int>(planeAW * 8 - 1);
        int bwy = (line + vsB) & static_cast<int>(planeAH * 8 - 1);
        u32 bcellAddr = (nameB + ((bwy >> 3) * planeAW + (bwx >> 3)) * 2) & 0xFFFF;
        u16 bcell = static_cast<u16>(readVramWord(bcellAddr));
        u32 btile = bcell & 0x7FF;
        u32 bpix = tilePixel(vram_.data(), btile * 32, bwx & 7, bwy & 7,
                             (bcell & 0x0800) != 0, (bcell & 0x1000) != 0);
        u32 colorB = bpix ? paletteColor(((bcell >> 13) & 3) * 16 + bpix) : 0;
        int prioB = bpix ? ((bcell & 0x8000) ? 2 : 0) : -1;

        u32 color = backdrop;
        if (colorB) color = colorB;
        if (colorA) color = colorA;

        // Sprites are resolved by scanning the list for this pixel. This is
        // intentionally simple but preserves per-sprite priority and limits.
        u32 spriteColor = 0;
        int spritePrio = -1;
        if (satBase < 0xFC00) {
            int maxSprites = (width == 320) ? 20 : 16;
            int count = 0;
            int link = 0;
            for (int i = 0; i < 80 && count < maxSprites; ++i) {
                u32 sa = (satBase + link * 8) & 0xFFFF;
                u16 sy = static_cast<u16>(readVramWord(sa));
                u16 ssize = static_cast<u16>(readVramWord(sa + 2));
                u16 sattr = static_cast<u16>(readVramWord(sa + 6));
                int top = static_cast<int>(sy & 0x1FF) - 128;
                int sw = (((ssize >> 2) & 3) + 1) * 8;
                int sh = ((ssize & 3) + 1) * 8;
                int left = static_cast<int>(readVramWord(sa + 6) & 0x1FF) - 128;
                // X position is in the low 9 bits of the attribute word.
                left = static_cast<int>(sattr & 0x1FF) - 128;
                int screenXAdjusted = screenX + xoff;
                if (screenXAdjusted >= left && screenXAdjusted < left + sw &&
                    line + 128 >= top && line + 128 < top + sh) {
                    u32 pat = static_cast<u16>(readVramWord(sa + 4)) & 0x7FF;
                    u16 attr = static_cast<u16>(readVramWord(sa + 6));
                    bool hf = (attr & 0x0800) != 0, vf = (attr & 0x1000) != 0;
                    u32 spal = (attr >> 13) & 3;
                    int px = screenXAdjusted - left;
                    int py = (line + 128) - top;
                    int tileX = px >> 3, tileY = py >> 3;
                    if (hf) tileX = (((ssize >> 2) & 3)) - tileX;
                    if (vf) tileY = ((ssize & 3)) - tileY;
                    u32 tileAddr = (pat + (tileY * (((ssize >> 2) & 3) + 1) + tileX) * 2) * 32;
                    u32 spix = tilePixel(vram_.data(), tileAddr, px & 7, py & 7, hf, vf);
                    if (spix) {
                        u32 sc = paletteColor(spal * 16 + spix);
                        int sprio = (attr & 0x8000) ? 3 : 1;
                        if (sprio >= spritePrio) { spritePrio = sprio; spriteColor = sc; }
                        break; // highest-priority sprite wins
                    }
                }
                link = (ssize >> 8) & 0x7F;
                if (link == 0) break;
                count++;
            }
        }
        if (spriteColor) {
            // Sprite priority bit 1 (low) sits above low-priority planes but
            // below high-priority planes; bit 3 is above everything.
            if (spritePrio >= 3 || (spritePrio > 0 && prioA < 2 && prioB < 2) ||
                (prioA < 0 && prioB < 0))
                color = spriteColor;
        }
        out[xoff + sx] = color;
    }
    return width;
}

} // namespace md
