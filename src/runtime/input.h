#pragma once
#include "common/types.h"

namespace md {

struct InputState {
    // Active-high button mask using Controllers::Button bit assignments.
    u16 port1 = 0;
    u16 port2 = 0;
    bool quit = false;
    bool reset = false;
    bool saveState = false;
};

} // namespace md
