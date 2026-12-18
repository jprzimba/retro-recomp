#pragma once
#include "common/types.h"
#include <array>

namespace RetroRecomp {

struct InputState {
    // Active-high button mask using Controllers::Button bit assignments.
    u16 port1 = 0;
    u16 port2 = 0;
    bool quit = false;
    bool reset = false;
    bool saveState = false;
};

// Remappable pad actions. The index is the Mega Drive pad bit position,
// so the action's Controllers::Button value is (1u << index):
// Up, Down, Left, Right, B, C, A, Start, Z, Y, X, Mode.
enum PadAction : int {
    PA_Up = 0,
    PA_Down,
    PA_Left,
    PA_Right,
    PA_B,
    PA_C,
    PA_A,
    PA_Start,
    PA_Z,
    PA_Y,
    PA_X,
    PA_Mode,
    PA_Count,
};

// User-remappable device bindings for ONE player, persisted in
// settings.ini and edited from the launcher's Settings tab (Settings
// holds one InputBindings per player; Player 1 uses the legacy keys,
// Player 2 the p2-prefixed ones). Each device list ORs its sources:
// an action is pressed when any bound source is active. Gamepads are
// assigned per player by connection order (first pad = Player 1,
// second pad = Player 2); the keyboard sets are independent.
struct InputBindings {
    // Windows virtual-key code per action (0 = unbound), keyboard only.
    std::array<int, PA_Count> keyboardVk{};
    // XInput wButtons mask per action (0 = unbound).
    std::array<u16, PA_Count> xinputMask{};
    // Sony abstract button mask per action (SonyButton bits from
    // common/sony_pad.h, 0 = unbound).
    std::array<u32, PA_Count> sonyMask{};
    bool operator==(const InputBindings&) const = default;
};

// The factory layouts. Player 1: arrows + Z/X/C + Enter on keyboard,
// the previous hard-coded XInput layout (extended with Y/LB/RB for the
// 6-button actions), and the PlayStation layout from the Sony pad
// support. Player 2: WASD + F/G/H + Space on keyboard (disjoint from
// Player 1's keys so both can share one keyboard), same pad layouts.
[[nodiscard]] InputBindings defaultInputBindings();
[[nodiscard]] InputBindings defaultPlayer2InputBindings();

// Translate abstract Sony button bits (SonyButton in common/sony_pad.h) to a
// Mega Drive pad mask (Controllers::Button bits) through the user's bindings.
[[nodiscard]] u16 applySonyBindings(u32 abstract, const InputBindings& bindings);

} // namespace RetroRecomp
