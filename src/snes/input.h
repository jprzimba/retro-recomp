#pragma once
// SNES controller actions and remappable bindings.
//
// Kept separate from the Mega Drive PadAction/InputBindings so SNES button
// names (A/B/X/Y/L/R/Start/Select) and SNES auto-joypad bit positions never
// depend on Mega Drive controller conventions. Bindings are stored in
// settings.ini under snes* keys and edited from the launcher's Controls tab
// when a SNES ROM is loaded; snesgame polls them through
// renderer/input_device.cpp.
#include "common/sony_pad.h"
#include "common/types.h"
#include <array>
#include <ostream>
#include <string>
#include <windows.h>

namespace RetroRecomp::snes {

enum SnesPadAction : int {
    SnesPA_Up = 0,
    SnesPA_Down,
    SnesPA_Left,
    SnesPA_Right,
    SnesPA_A,
    SnesPA_B,
    SnesPA_X,
    SnesPA_Y,
    SnesPA_L,
    SnesPA_R,
    SnesPA_Start,
    SnesPA_Select,
    SnesPA_Count,
};

inline constexpr int kSnesActionCount = SnesPA_Count;

// User-remappable device bindings for one SNES player. Same persistence
// model as Mega Drive InputBindings: per-action keyboard VK, XInput mask and
// Sony abstract mask; an action fires when any bound source is active.
struct SnesInputBindings {
    std::array<int, kSnesActionCount> keyboardVk{};
    std::array<u16, kSnesActionCount> xinputMask{};
    std::array<u32, kSnesActionCount> sonyMask{};
    bool operator==(const SnesInputBindings&) const = default;
};

// SNES auto-joypad masks (match kSnesPad* in snes/machine.h) indexed by
// SnesPadAction.
inline constexpr u16 kSnesActionPadBits[kSnesActionCount] = {
    0x0800, // Up
    0x0400, // Down
    0x0200, // Left
    0x0100, // Right
    0x0080, // A
    0x8000, // B
    0x0040, // X
    0x4000, // Y
    0x0020, // L
    0x0010, // R
    0x1000, // Start
    0x2000, // Select
};

// Converts an SnesPadAction-indexed bitmask to the auto-joypad bit layout
// consumed by SnesMachine::runFrame().
[[nodiscard]] inline u16 snesPadMaskFromActions(u16 actionMask) {
    u16 pad = 0;
    for (int i = 0; i < kSnesActionCount; ++i) {
        if (actionMask & (1u << i)) pad = static_cast<u16>(pad | kSnesActionPadBits[i]);
    }
    return pad;
}

inline SnesInputBindings defaultSnesInputBindings() {
    SnesInputBindings b;
    // Player 1 keyboard: arrows, X = A, Z = B, C = X, V = Y, Q/E = L/R,
    // Enter = Start, Shift = Select. These preserve the standalone host's
    // previous keyboard layout for the remapped model.
    b.keyboardVk = { VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT,
                     'X', 'Z', 'C', 'V',
                     'Q', 'E', VK_RETURN, VK_SHIFT };
    // Gamepad defaults follow physical SNES button positions: B (bottom) ->
    // Xbox A / PlayStation Cross, A (right) -> Xbox B / Circle, Y (left) ->
    // Xbox X / Square, X (top) -> Xbox Y / Triangle. This matches games'
    // physical expectations (e.g. Mega Man X shoot on Y -> Square, run/carry
    // in Super Mario World on Y/X -> Square/Triangle, jump on B -> Cross).
    b.xinputMask = { 0x0001, 0x0002, 0x0004, 0x0008,
                     0x2000, 0x1000, 0x8000, 0x4000,
                     0x0100, 0x0200, 0x0010, 0x0020 };
    b.sonyMask = { SonyDpadUp, SonyDpadDown, SonyDpadLeft, SonyDpadRight,
                   SonyCircle, SonyCross, SonyTriangle, SonySquare,
                   SonyL1, SonyR1, SonyOptions, SonyShare };
    return b;
}

// Older builds assigned pad faces by label (SNES A=Cross, B=Circle, X=Square,
// Y=Triangle; Xbox A/B/X/Y = A/B/X/Y). Upgrade untouched factory layouts in
// existing settings.ini files to the physical-position layout above while
// leaving user-customized face bindings alone.
inline void migrateLegacySnesPadBindings(SnesInputBindings& b) {
    if (b.xinputMask[SnesPA_A] == 0x1000 && b.xinputMask[SnesPA_B] == 0x2000 &&
        b.xinputMask[SnesPA_X] == 0x4000 && b.xinputMask[SnesPA_Y] == 0x8000) {
        b.xinputMask[SnesPA_A] = 0x2000;
        b.xinputMask[SnesPA_B] = 0x1000;
        b.xinputMask[SnesPA_X] = 0x8000;
        b.xinputMask[SnesPA_Y] = 0x4000;
    }
    if (b.sonyMask[SnesPA_A] == SonyCross && b.sonyMask[SnesPA_B] == SonyCircle &&
        b.sonyMask[SnesPA_X] == SonySquare && b.sonyMask[SnesPA_Y] == SonyTriangle) {
        b.sonyMask[SnesPA_A] = SonyCircle;
        b.sonyMask[SnesPA_B] = SonyCross;
        b.sonyMask[SnesPA_X] = SonyTriangle;
        b.sonyMask[SnesPA_Y] = SonySquare;
    }
}

inline SnesInputBindings defaultSnesPlayer2InputBindings() {
    SnesInputBindings b = defaultSnesInputBindings(); // same pad layouts
    // Keyboard: WASD + F/G/H/J, R/T for L/R, Space = Start, B = Select.
    // Deliberately disjoint from Player 1's keys.
    b.keyboardVk = { 'W', 'S', 'A', 'D',
                     'F', 'G', 'H', 'J',
                     'R', 'T', VK_SPACE, 'B' };
    return b;
}

inline constexpr const char* kSnesActionNames[kSnesActionCount] = {
    "Up", "Down", "Left", "Right", "A", "B", "X", "Y", "L", "R", "Start", "Select"
};

inline bool loadSnesBindingSetting(std::array<SnesInputBindings, 2>& bindings,
                                   const std::string& key, int value) {
    const bool p2 = key.rfind("snesP2", 0) == 0;
    if (!p2 && key.rfind("snes", 0) != 0) return false;
    for (int i = 0; i < kSnesActionCount; ++i) {
        const std::string name = kSnesActionNames[i];
        if (!p2) {
            if (key == "snesKey" + name) {
                bindings[0].keyboardVk[i] = value;
                return true;
            }
            if (key == "snesPadXbox" + name) {
                bindings[0].xinputMask[i] = static_cast<u16>(value);
                return true;
            }
            if (key == "snesPadSony" + name) {
                bindings[0].sonyMask[i] = static_cast<u32>(value);
                return true;
            }
        } else {
            if (key == "snesP2Key" + name) {
                bindings[1].keyboardVk[i] = value;
                return true;
            }
            if (key == "snesP2PadXbox" + name) {
                bindings[1].xinputMask[i] = static_cast<u16>(value);
                return true;
            }
            if (key == "snesP2PadSony" + name) {
                bindings[1].sonyMask[i] = static_cast<u32>(value);
                return true;
            }
        }
    }
    return key.rfind("snes", 0) == 0;
}

inline void saveSnesBindings(std::ostream& f, const std::array<SnesInputBindings, 2>& bindings) {
    for (int i = 0; i < kSnesActionCount; ++i) {
        const char* name = kSnesActionNames[i];
        f << "snesKey" << name << "=" << bindings[0].keyboardVk[i] << "\n"
          << "snesPadXbox" << name << "=" << bindings[0].xinputMask[i] << "\n"
          << "snesPadSony" << name << "=" << bindings[0].sonyMask[i] << "\n"
          << "snesP2Key" << name << "=" << bindings[1].keyboardVk[i] << "\n"
          << "snesP2PadXbox" << name << "=" << bindings[1].xinputMask[i] << "\n"
          << "snesP2PadSony" << name << "=" << bindings[1].sonyMask[i] << "\n";
    }
}

} // namespace RetroRecomp::snes
