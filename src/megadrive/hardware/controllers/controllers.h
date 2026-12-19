#pragma once
#include "common/types.h"
#include <array>

namespace RetroRecomp {

// Standard 3-button Mega Drive controller protocol, plus an optional 6-button
// extension sequence used by some games. Buttons are stored active-high in
// `buttons`; the ports return active-low.
class Controllers {
public:
    enum Button : u16 {
        Up = 1 << 0,
        Down = 1 << 1,
        Left = 1 << 2,
        Right = 1 << 3,
        B = 1 << 4,
        C = 1 << 5,
        A = 1 << 6,
        Start = 1 << 7,
        Z = 1 << 8,
        Y = 1 << 9,
        X = 1 << 10,
        Mode = 1 << 11
    };

    void reset();
    void setButtons(int port, u16 buttons);
    void setSixButton(int port, bool enabled);
    // 68k byte access to the data/control registers. `cycles` is the
    // current 68000 cycle count (totalCycles + frame cycles), used for
    // the 6-button pad's TH timeout (see controllers.cpp); callers
    // without a cycle clock pass 0 and the timeout never fires.
    u8 readData(int port, u64 cycles = 0);
    void writeData(int port, u8 value, u64 cycles = 0);
    void writeControl(int port, u8 value);
    u8 readControl(int port) const { return port >= 0 && port < 3 ? ports_[port].control : 0xFF; }

private:
    struct Port {
        u16 buttons = 0;
        u8 control = 0;
        bool th = true;
        bool sixButton = false;
        int counter = 0;
        bool lastTh = true;
        // 68000 cycle of the last TH level change, for the 6-button
        // timeout: hardware resets the phase counter when TH has not
        // changed for ~1.5 ms, so a game polling once per frame never
        // reaches the third phase (see controllers.cpp).
        u64 thEdgeCycles = 0;
        bool thEdgeSeen = false;
    };
    void applyThTimeout(Port& port, u64 cycles);
    std::array<Port, 3> ports_{};
};

} // namespace RetroRecomp
