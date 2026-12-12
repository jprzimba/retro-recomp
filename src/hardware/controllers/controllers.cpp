#include "hardware/controllers/controllers.h"
#include <cstdio>
#include <cstdlib>

namespace md {

void Controllers::reset() {
    ports_ = {};
    // Control registers reset to 0. Golden Axe's boot code reads bit 6 of
    // the port-3 control register ($A1000D) to detect TMSS hardware and
    // skips its pad-table setup ($FE38) when it reads high; with the old
    // 0x40 reset value the A/B buttons never reached the game.
    for (auto& p : ports_) { p.control = 0x00; p.th = true; p.lastTh = true; }
}

void Controllers::setButtons(int port, u16 buttons) {
    if (port >= 0 && port < 3) ports_[port].buttons = static_cast<u16>(buttons & 0x0FFF); // active-high pressed mask
}

void Controllers::setSixButton(int port, bool enabled) {
    if (port >= 0 && port < 3) ports_[port].sixButton = enabled;
}

u8 Controllers::readData(int port) {
    if (port < 0 || port >= 3) return 0xFF;
    Port& p = ports_[port];
    u16 b = p.buttons;
    // Active-low outputs: a pressed button reads as 0.
    u8 v = 0x30;
    if (p.th && p.sixButton && p.counter == 2) {
        // 6-button third phase (TH high on the second cycle): bits
        // 5-2 = Z/Y/X/Mode, bits 1-0 read 0 — the signature games use
        // to detect a 6-button pad (a 3-button pad echoes Up/Down here).
        v = static_cast<u8>(v | 0x0C); // bits 3-2 released-high
        if (b & Z) v = static_cast<u8>(v & ~0x20);
        if (b & Y) v = static_cast<u8>(v & ~0x10);
        if (b & X) v = static_cast<u8>(v & ~0x08);
        if (b & Mode) v = static_cast<u8>(v & ~0x04);
        v = static_cast<u8>(v & ~0x03);
    } else if (p.th) {
        // TH=1: bits 5-4 = C/B, bits 3-0 = Right/Left/Down/Up.
        v |= 0x0F;
        v = static_cast<u8>(v & ~(b & 0x0F));
        if (b & B) v = static_cast<u8>(v & ~0x10);
        if (b & C) v = static_cast<u8>(v & ~0x20);
    } else {
        // TH=0: bits 5-4 = Start/A, bits 1-0 = Down/Up, bits 3-2 = 0.
        v |= 0x03;
        v = static_cast<u8>(v & ~(b & 0x03));
        if (b & A) v = static_cast<u8>(v & ~0x10);
        if (b & Start) v = static_cast<u8>(v & ~0x20);
    }
    const u8 result = static_cast<u8>(v | (p.th ? 0x40 : 0x00));
    static const bool trace = std::getenv("MD_PAD_TRACE") != nullptr;
    if (trace) {
        std::printf("PAD port=%d th=%d buttons=%03X -> %02X\n", port, p.th ? 1 : 0,
                    static_cast<unsigned>(b), static_cast<unsigned>(result));
        std::fflush(stdout);
    }
    return result;
}

void Controllers::writeData(int port, u8 value) {
    if (port < 0 || port >= 3) return;
    Port& p = ports_[port];
    bool newTh = (value & 0x40) != 0;
    if (newTh != p.lastTh) {
        p.lastTh = newTh;
        if (!newTh) {
            ++p.counter;
            if (p.counter >= 3 && p.sixButton) p.counter = 0;
        }
    }
    p.th = newTh;
}

void Controllers::writeControl(int port, u8 value) {
    if (port >= 0 && port < 3) ports_[port].control = value;
}

} // namespace md
