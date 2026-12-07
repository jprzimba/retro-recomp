#include "hardware/controllers/controllers.h"

namespace md {

void Controllers::reset() {
    ports_ = {};
    for (auto& p : ports_) { p.control = 0x40; p.th = true; p.lastTh = true; }
}

void Controllers::setButtons(int port, u16 buttons) {
    if (port >= 0 && port < 3) ports_[port].buttons = buttons | 0x0FFF; // active-low idle high
}

void Controllers::setSixButton(int port, bool enabled) {
    if (port >= 0 && port < 3) ports_[port].sixButton = enabled;
}

u8 Controllers::readData(int port) {
    if (port < 0 || port >= 3) return 0xFF;
    Port& p = ports_[port];
    u16 b = p.buttons;
    u8 v = 0x3F;
    if (p.th) {
        // TH=1: C B Right Left Down Up
        v = static_cast<u8>(0x30 | (b & 0x0F)); // 0x30 = C/B idle high
        if (b & B) v &= static_cast<u8>(~0x10);
        if (b & C) v &= static_cast<u8>(~0x20);
    } else {
        // TH=0: Start A 0 0 Down Up
        v = static_cast<u8>(0x30 | (b & 0x0F));
        if (b & A) v &= static_cast<u8>(~0x10);
        if (b & Start) v &= static_cast<u8>(~0x20);
    }
    return static_cast<u8>(v | (p.th ? 0x40 : 0x00));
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
