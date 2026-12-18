#include "snes/ppu.h"
#include <algorithm>
#include <cstring>

namespace RetroRecomp::snes {

SnesPpu::SnesPpu() { reset(); }

void SnesPpu::reset() {
    vram_.assign(0x10000, 0);
    cgram_.assign(256, 0);
    oam_.assign(544, 0);
    inidisp_ = 0x80;
    obsel_ = 0;
    oamAddrLow_ = oamAddrHigh_ = 0;
    oamWord_ = 0;
    oamHighLatch_ = false;
    oamLatch_ = 0;
    bgmode_ = 0;
    mosaic_ = 0;
    std::memset(bgsc_, 0, sizeof bgsc_);
    bg12nba_ = bg34nba_ = 0;
    std::memset(scroll_, 0, sizeof scroll_);
    ofsPrev1_ = ofsPrev2_ = 0;
    m7sel_ = 0;
    std::memset(m7_, 0, sizeof m7_);
    m7Prev_ = 0;
    vmain_ = 0;
    vramAddr_ = 0;
    vramReadLatch_ = 0;
    cgramAddr_ = 0;
    cgramHighLatch_ = false;
    cgramLatch_ = 0;
    w12sel_ = w34sel_ = wobjsel_ = 0;
    std::memset(wh_, 0, sizeof wh_);
    wbglog_ = wobjlog_ = 0;
    tm_ = ts_ = tmw_ = tsw_ = 0;
    cgwsel_ = cgadsub_ = coldata_ = 0;
    setini_ = 0;
    inVBlank_ = false;
    scanline_ = 0;
    hCounter_ = vCounter_ = 0;
    counterHigh_ = false;
    field_ = false;
    cgramReadHigh_ = false;
    cgramReadLatch_ = 0;
    mpyResult_ = 0;
}

u16 SnesPpu::mapVramWord(u16 w) const {
    // $2115 bits 3-2 select the address translation (0=none, 8/9/10-bit
    // rotate); bits 1-0 select the increment step.
    switch ((vmain_ >> 2) & 3) {
    case 1: return static_cast<u16>((w & 0xFF00) | ((w & 0x001F) << 3) | ((w >> 5) & 0x0007));
    case 2: return static_cast<u16>((w & 0xFE00) | ((w & 0x003E) << 3) | ((w >> 6) & 0x0007));
    case 3: return static_cast<u16>((w & 0xFC00) | ((w & 0x007C) << 3) | ((w >> 7) & 0x0007));
    default: return w;
    }
}

void SnesPpu::incrementVram() {
    const u8 amount = static_cast<u8>(vmain_ & 3);
    const u16 inc = amount == 0 ? 1 : (amount == 1 ? 32 : 128);
    vramAddr_ = static_cast<u16>(vramAddr_ + inc);
}

void SnesPpu::writeVram(u8 reg, u8 value) {
    const u16 mapped = mapVramWord(vramAddr_);
    const u16 byteAddr = static_cast<u16>(mapped << 1);
    const bool high = reg == 0x19;
    vram_[(byteAddr + (high ? 1 : 0)) & 0xFFFF] = value;
    const bool incrementAfterHigh = (vmain_ & 0x80) != 0;
    if (high == incrementAfterHigh) incrementVram();
}

u8 SnesPpu::readVram(u8 reg) {
    const u16 mapped = mapVramWord(vramAddr_);
    const u16 byteAddr = static_cast<u16>(mapped << 1);
    const bool high = reg == 0x3A;
    const u8 value = vram_[(byteAddr + (high ? 1 : 0)) & 0xFFFF];
    const bool incrementAfterHigh = (vmain_ & 0x80) != 0;
    if (high == incrementAfterHigh) incrementVram();
    return value;
}

void SnesPpu::writeCgram(u8 value) {
    if (!cgramHighLatch_) {
        cgramLatch_ = value;
        cgramHighLatch_ = true;
    } else {
        cgram_[cgramAddr_ & 0xFF] = static_cast<u16>((cgramLatch_ | (value << 8)) & 0xFFFF);
        cgramAddr_ = static_cast<u8>(cgramAddr_ + 1);
        cgramHighLatch_ = false;
    }
}

u8 SnesPpu::readCgram() {
    const u16 color = cgram_[cgramAddr_ & 0xFF];
    if (!cgramReadHigh_) {
        cgramReadHigh_ = true;
        return static_cast<u8>(color & 0xFF);
    }
    cgramReadHigh_ = false;
    cgramAddr_ = static_cast<u8>(cgramAddr_ + 1);
    return static_cast<u8>(color >> 8);
}

void SnesPpu::writeOam(u8 value) {
    if (oamWord_ < 256) {
        if (!oamHighLatch_) {
            oamLatch_ = value;
            oamHighLatch_ = true;
        } else {
            oam_[(oamWord_ * 2) & 0x1FF] = oamLatch_;
            oam_[(oamWord_ * 2 + 1) & 0x1FF] = value;
            oamWord_ = static_cast<u16>((oamWord_ + 1) & 0x1FF);
            oamHighLatch_ = false;
        }
    } else {
        // High table: 16 words (32 bytes) at OAM[512..543], written immediately.
        const u16 idx = static_cast<u16>(512 + ((oamWord_ - 256) & 15) * 2 + (oamHighLatch_ ? 1 : 0));
        oam_[idx] = value;
        if (oamHighLatch_) {
            oamHighLatch_ = false;
            oamWord_ = static_cast<u16>(256 + ((oamWord_ - 256 + 1) & 15));
        } else {
            oamHighLatch_ = true;
        }
    }
}

u8 SnesPpu::readOam() {
    const u16 idx = static_cast<u16>((oamWord_ * 2 + (oamHighLatch_ ? 1 : 0)) & 0x1FF);
    const u8 value = oam_[idx];
    if (oamHighLatch_) {
        oamHighLatch_ = false;
        oamWord_ = static_cast<u16>((oamWord_ + 1) & 0x1FF);
    } else {
        oamHighLatch_ = true;
    }
    return value;
}

void SnesPpu::writeReg(u8 reg, u8 value) {
    switch (reg) {
    case 0x00: inidisp_ = value; break;
    case 0x01: obsel_ = value; break;
    case 0x02:
        oamAddrLow_ = value;
        oamWord_ = static_cast<u16>(((oamAddrHigh_ & 1) << 8) | oamAddrLow_);
        oamHighLatch_ = false;
        break;
    case 0x03:
        oamAddrHigh_ = value;
        oamWord_ = static_cast<u16>(((value & 1) << 8) | oamAddrLow_);
        oamHighLatch_ = false;
        break;
    case 0x04: writeOam(value); break;
    case 0x05: bgmode_ = value; break;
    case 0x06: mosaic_ = value; break;
    case 0x07: case 0x08: case 0x09: case 0x0A:
        bgsc_[reg - 0x07] = value;
        break;
    case 0x0B: bg12nba_ = value; break;
    case 0x0C: bg34nba_ = value; break;
    case 0x0D: case 0x0E: case 0x0F: case 0x10:
    case 0x11: case 0x12: case 0x13: case 0x14: {
        const int idx = reg - 0x0D;
        const bool horizontal = (idx & 1) == 0;
        if (horizontal) {
            scroll_[idx] = static_cast<u16>((static_cast<u16>(value) << 8) | (ofsPrev1_ & 0xF8) | (ofsPrev2_ & 0x07));
            ofsPrev1_ = value;
            ofsPrev2_ = value;
        } else {
            scroll_[idx] = static_cast<u16>((static_cast<u16>(value) << 8) | ofsPrev1_);
            ofsPrev1_ = value;
        }
        break;
    }
    case 0x15: vmain_ = value; break;
    case 0x16: vramAddr_ = static_cast<u16>((vramAddr_ & 0xFF00) | value); break;
    case 0x17: vramAddr_ = static_cast<u16>((vramAddr_ & 0x00FF) | (static_cast<u16>(value) << 8)); break;
    case 0x18: case 0x19: writeVram(reg, value); break;
    case 0x1A: m7sel_ = value; break;
    case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F: case 0x20: {
        const int idx = reg - 0x1B;
        m7_[idx] = static_cast<u16>((static_cast<u16>(value) << 8) | m7Prev_);
        m7Prev_ = value;
        if (idx == 0 || idx == 1) {
            const s16 a = static_cast<s16>(m7_[0]);
            const s16 b = static_cast<s16>(m7_[1] & 0xFF); // signed 8-bit multiplier
            mpyResult_ = static_cast<u32>(static_cast<s32>(a) * static_cast<s32>(b));
        }
        break;
    }
    case 0x21: cgramAddr_ = value; cgramHighLatch_ = false; break;
    case 0x22: writeCgram(value); break;
    case 0x23: w12sel_ = value; break;
    case 0x24: w34sel_ = value; break;
    case 0x25: wobjsel_ = value; break;
    case 0x26: case 0x27: case 0x28: case 0x29: wh_[reg - 0x26] = value; break;
    case 0x2A: wbglog_ = value; break;
    case 0x2B: wobjlog_ = value; break;
    case 0x2C: tm_ = value; break;
    case 0x2D: ts_ = value; break;
    case 0x2E: tmw_ = value; break;
    case 0x2F: tsw_ = value; break;
    case 0x30: cgwsel_ = value; break;
    case 0x31: cgadsub_ = value; break;
    case 0x32: coldata_ = value; break;
    case 0x33: setini_ = value; break;
    default: break;
    }
}

u8 SnesPpu::stat78() const {
    return static_cast<u8>((field_ ? 0x80 : 0x00) | 0x02); // NTSC, PPU2 version 2
}

u8 SnesPpu::readReg(u8 reg) {
    switch (reg) {
    case 0x34: return static_cast<u8>(mpyResult_ & 0xFF);
    case 0x35: return static_cast<u8>((mpyResult_ >> 8) & 0xFF);
    case 0x36: return static_cast<u8>((mpyResult_ >> 16) & 0xFF);
    case 0x37:
        hCounter_ = 0;
        vCounter_ = static_cast<u8>(scanline_);
        counterHigh_ = false;
        return 0;
    case 0x38: return readOam();
    case 0x39: return readVram(0x39);
    case 0x3A: return readVram(0x3A);
    case 0x3B: return readCgram();
    case 0x3C: {
        const u8 v = counterHigh_ ? static_cast<u8>((hCounter_ >> 8) & 1)
                                  : static_cast<u8>(hCounter_ & 0xFF);
        counterHigh_ = !counterHigh_;
        return v;
    }
    case 0x3D: {
        const u8 v = counterHigh_ ? static_cast<u8>((vCounter_ >> 8) & 1)
                                  : static_cast<u8>(vCounter_ & 0xFF);
        counterHigh_ = !counterHigh_;
        return v;
    }
    case 0x3E: return stat77();
    case 0x3F: field_ = !field_; counterHigh_ = false; return stat78();
    default: return 0;
    }
}

u16 SnesPpu::cgramAt(u16 bgr) const {
    return cgram_[bgr & 0xFF];
}

u32 SnesPpu::colorToArgb(u16 bgr) const {
    const u32 r = static_cast<u32>(bgr & 0x1F) << 3;
    const u32 g = static_cast<u32>((bgr >> 5) & 0x1F) << 3;
    const u32 b = static_cast<u32>((bgr >> 10) & 0x1F) << 3;
    const u32 br = static_cast<u32>(brightness()) + 1;
    const u32 r2 = std::min<u32>(255, (r * br) >> 4);
    const u32 g2 = std::min<u32>(255, (g * br) >> 4);
    const u32 b2 = std::min<u32>(255, (b * br) >> 4);
    return 0xFF000000u | (r2 << 16) | (g2 << 8) | b2;
}

bool SnesPpu::sampleBg(int bg, int x, int y, u16& colorOut, int& scoreOut) const {
    const int mode = bgmode_ & 7;
    int bpp = 0;
    if (mode == 0) bpp = 2;
    else if (mode == 1) bpp = bg < 2 ? 4 : (bg == 2 ? 2 : 0);
    else if (mode == 3) bpp = bg == 0 ? 8 : (bg == 1 ? 4 : 0);
    else if (mode == 7) bpp = bg == 0 ? 8 : 0;
    else if (mode == 2) bpp = bg < 2 ? 4 : 0;
    else if (mode == 4) bpp = bg == 0 ? 8 : (bg == 1 ? 2 : 0);
    else if (mode == 5) bpp = bg == 0 ? 4 : (bg == 1 ? 2 : 0);
    else if (mode == 6) bpp = bg == 0 ? 4 : 0;
    if (bpp == 0) return false;

    if (mode == 7) {
        // Mode 7: affine transform of the 128x128 tilemap; 8bpp tiles.
        const s16 A = static_cast<s16>(m7_[0]);
        const s16 B = static_cast<s16>(m7_[1]);
        const s16 C = static_cast<s16>(m7_[2]);
        const s16 D = static_cast<s16>(m7_[3]);
        const s16 cx = static_cast<s16>(m7_[4] << 3) >> 8; // 13-bit signed center
        const s16 cy = static_cast<s16>(m7_[5] << 3) >> 8;
        const s16 hofs = static_cast<s16>(scroll_[0]) >> 3;
        const s16 vofs = static_cast<s16>(scroll_[1]) >> 3;
        const int sx = x + hofs - cx;
        const int sy = y + vofs - cy;
        const int fx = (A * sx + B * sy + (cx << 8)) & 0xFFFFFF;
        const int fy = (C * sx + D * sy + (cy << 8)) & 0xFFFFFF;
        int tx = (fx >> 8) & 0x3FF;
        int ty = (fy >> 8) & 0x3FF;
        if ((m7sel_ & 0x80) == 0) { tx &= 0x3FF; ty &= 0x3FF; }
        if (tx >= 1024 || ty >= 1024) return false;
        const int tile = ((ty >> 3) & 127) * 128 + ((tx >> 3) & 127);
        const u8 chr = vram_[(tile * 2) & 0xFFFF];
        const u8 attr = vram_[(tile * 2 + 1) & 0xFFFF];
        (void)attr;
        int px = tx & 7, py = ty & 7;
        if (m7sel_ & 1) px = 7 - px;
        if (m7sel_ & 2) py = 7 - py;
        const u16 tileAddr = static_cast<u16>((chr << 6) + py * 8 + px);
        const u8 color = vram_[tileAddr & 0xFFFF];
        if (color == 0) return false;
        colorOut = static_cast<u16>((m7sel_ & 0x40) ? (color & 0xFF) : color);
        scoreOut = 5;
        return true;
    }

    const u16 hofs = scroll_[bg * 2] & 0x3FF;
    const u16 vofs = scroll_[bg * 2 + 1] & 0x3FF;
    const u8 bgsc = bgsc_[bg];
    const int mapW = (bgsc & 1) ? 64 : 32;
    const int mapH = (bgsc & 2) ? 64 : 32;
    const int tx = ((x + hofs) >> 3) & (mapW - 1);
    const int ty = ((y + vofs) >> 3) & (mapH - 1);
    const int sx = tx >> 5, sy = ty >> 5;
    const u32 baseByte = static_cast<u32>(bgsc & 0xFC) << 9;
    const u32 screenByte = static_cast<u32>((bgsc & 1) ? 0x800 : 0);
    const u32 screenOffset = static_cast<u32>(sx) * screenByte +
                             static_cast<u32>(sy) * static_cast<u32>((bgsc & 1) ? 0x1000 : 0x800);
    const u32 entryAddr = (baseByte + screenOffset + static_cast<u32>((ty & 31) * 32 + (tx & 31)) * 2) & 0xFFFF;
    const u16 entry = vramRead16(static_cast<u16>(entryAddr));
    const u16 tile = entry & 0x3FF;
    const u16 palette = (entry >> 10) & 7;
    const bool prio = (entry & 0x2000) != 0;
    const bool hflip = (entry & 0x4000) != 0;
    const bool vflip = (entry & 0x8000) != 0;
    int px = (x + hofs) & 7, py = (y + vofs) & 7;
    if (hflip) px = 7 - px;
    if (vflip) py = 7 - py;
    const u16 nba = (bg == 0 || bg == 2) ? (bg12nba_ & 0x0F) : (bg12nba_ >> 4);
    const u16 nba2 = (bg == 2) ? (bg34nba_ & 0x0F) : 0;
    const u32 charBase = static_cast<u32>((bg == 2) ? nba2 : ((bg & 1) ? nba : (bg12nba_ & 0x0F))) << 13;
    u8 color = 0;
    if (bpp == 4) {
        const u32 tileAddr = (charBase + static_cast<u32>(tile) * 32) & 0xFFFF;
        const u8 p0 = vramRead8(static_cast<u16>((tileAddr + py * 2) & 0xFFFF));
        const u8 p1 = vramRead8(static_cast<u16>((tileAddr + py * 2 + 1) & 0xFFFF));
        const u8 p2 = vramRead8(static_cast<u16>((tileAddr + 16 + py * 2) & 0xFFFF));
        const u8 p3 = vramRead8(static_cast<u16>((tileAddr + 16 + py * 2 + 1) & 0xFFFF));
        const int bit = 7 - px;
        color = static_cast<u8>(((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1) |
                                (((p2 >> bit) & 1) << 2) | (((p3 >> bit) & 1) << 3));
        if (color == 0) return false;
        colorOut = static_cast<u16>(palette * 16 + color);
    } else if (bpp == 2) {
        const u32 tileAddr = (charBase + static_cast<u32>(tile) * 16) & 0xFFFF;
        const u8 p0 = vramRead8(static_cast<u16>((tileAddr + py) & 0xFFFF));
        const u8 p1 = vramRead8(static_cast<u16>((tileAddr + 8 + py) & 0xFFFF));
        const int bit = 7 - px;
        color = static_cast<u8>(((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1));
        if (color == 0) return false;
        colorOut = static_cast<u16>(palette * 4 + color);
    } else { // 8bpp
        const u32 tileAddr = (charBase + static_cast<u32>(tile) * 64) & 0xFFFF;
        u16 sy2 = static_cast<u16>((tileAddr + py * 8 + (px >> 1)) & 0xFFFF);
        u8 byte = vramRead8(sy2);
        color = (px & 1) ? static_cast<u8>(byte >> 4) : static_cast<u8>(byte & 0x0F);
        if (color == 0) return false;
        colorOut = color;
    }
    int base = (bg == 0) ? 12 : (bg == 1) ? 10 : (bg == 2) ? 6 : 5;
    if (prio) base += 10;
    scoreOut = base;
    return true;
}

bool SnesPpu::sampleSprite(int x, int y, u16& colorOut, int& scoreOut) const {
    // Sprite sizes: small/big from OBSEL bits 5-7.
    static const u8 kSizes[8][4] = {
        {8, 8, 16, 16}, {8, 8, 32, 32}, {8, 8, 64, 64}, {16, 16, 32, 32},
        {16, 16, 64, 64}, {32, 32, 64, 64}, {16, 32, 32, 64}, {16, 32, 32, 32},
    };
    const u8 sel = static_cast<u8>((obsel_ >> 5) & 7);
    const int smallW = kSizes[sel][0], smallH = kSizes[sel][1];
    const int bigW = kSizes[sel][2], bigH = kSizes[sel][3];
    const u32 objBase = static_cast<u32>(obsel_ & 7) << 14;
    bool found = false;
    int bestScore = -1;
    u16 bestColor = 0;
    int count = 0;
    for (int i = 127; i >= 0; --i) {
        const u8 xl = oam_[i * 4 + 0];
        const u8 yl = oam_[i * 4 + 1];
        const u8 tileLow = oam_[i * 4 + 2];
        const u8 attr = oam_[i * 4 + 3];
        const u8 hi = oam_[512 + (i >> 2)];
        const u8 shift = static_cast<u8>((i & 3) * 2);
        const int sx = static_cast<int>(xl) | (((hi >> shift) & 1) << 8);
        const bool large = ((hi >> (shift + 1)) & 1) != 0;
        const int sy = static_cast<int>(yl) + 1;
        const int w = large ? bigW : smallW;
        const int h = large ? bigH : smallH;
        if (x < sx || x >= sx + w || y < sy || y >= sy + h) continue;
        ++count;
        if (count > 32) break;
        int lx = x - sx, ly = y - sy;
        if (attr & 0x40) lx = w - 1 - lx;
        if (attr & 0x80) ly = h - 1 - ly;
        // 8x8 tile grid inside the sprite.
        const int gx = lx >> 3, gy = ly >> 3;
        const int tileX = gx * 8 + (lx & 7);
        const int tileY = gy * 8 + (ly & 7);
        int tile = tileLow | ((attr & 1) << 8);
        // 16x16 sprites use consecutive tiles in a 16x16 grid; larger sizes
        // use the name-select gap. Keep the common 8x8/16x16 arrangement.
        if (w >= 16) tile = (tile & ~1) + gx;
        if (h >= 16 && w < 16) tile = (tile & ~1) + gy;
        int px = lx & 7, py = ly & 7;
        const u32 charAddr = (objBase + static_cast<u32>(tile) * 32) & 0xFFFF;
        const u8 p0 = vramRead8(static_cast<u16>((charAddr + py * 2) & 0xFFFF));
        const u8 p1 = vramRead8(static_cast<u16>((charAddr + py * 2 + 1) & 0xFFFF));
        const u8 p2 = vramRead8(static_cast<u16>((charAddr + 16 + py * 2) & 0xFFFF));
        const u8 p3 = vramRead8(static_cast<u16>((charAddr + 16 + py * 2 + 1) & 0xFFFF));
        const int bit = 7 - px;
        const u8 color = static_cast<u8>(((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1) |
                                         (((p2 >> bit) & 1) << 2) | (((p3 >> bit) & 1) << 3));
        (void)tileX; (void)tileY;
        if (color == 0) continue;
        const u16 palette = static_cast<u16>((attr >> 1) & 7);
        const u16 cg = static_cast<u16>(128 + palette * 16 + color);
        const int prio = (attr >> 4) & 3;
        const int score = 8 + prio * 8; // approximate mode-1 ordering
        if (!found || score > bestScore) {
            found = true;
            bestScore = score;
            bestColor = cg;
        }
    }
    if (!found) return false;
    colorOut = bestColor;
    scoreOut = bestScore;
    return true;
}

void SnesPpu::render(SnesFramebuffer& fb) const {
    if (forcedBlank() || brightness() == 0 || (bgmode_ & 7) > 7) {
        std::fill(fb.pixels.begin(), fb.pixels.end(), 0xFF000000u);
        return;
    }
    const bool objEnabled = (tm_ & 0x10) != 0;
    const int mode = bgmode_ & 7;
    for (int y = 0; y < SnesFramebuffer::kHeight; ++y) {
        for (int x = 0; x < SnesFramebuffer::kWidth; ++x) {
            int bestScore = -1;
            u16 bestCg = 0;
            for (int bg = 0; bg < 4; ++bg) {
                if (!(tm_ & (1 << bg))) continue;
                if (mode == 1 && bg == 3) continue;
                if (mode == 0 && bg >= 4) continue;
                if (mode == 1 && bg >= 3) continue;
                u16 cg = 0;
                int score = 0;
                if (sampleBg(bg, x, y, cg, score) && score > bestScore) {
                    bestScore = score;
                    bestCg = cg;
                }
            }
            if (objEnabled) {
                u16 cg = 0;
                int score = 0;
                if (sampleSprite(x, y, cg, score) && (bestScore < 0 || score >= bestScore)) {
                    bestScore = score;
                    bestCg = cg;
                }
            }
            const u16 bgr = bestScore >= 0 ? cgramAt(bestCg) : cgramAt(0);
            fb.pixels[static_cast<size_t>(y * SnesFramebuffer::kWidth + x)] = colorToArgb(bgr);
        }
    }
}

} // namespace RetroRecomp::snes
