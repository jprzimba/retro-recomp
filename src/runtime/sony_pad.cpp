#include "runtime/sony_pad.h"
#include "hardware/controllers/controllers.h"

namespace md {

namespace {
// Stick deadzone in raw units around the 128 centre (reports are 0..255).
constexpr int kStickDeadzone = 32;
} // namespace

SonyPadState parseSonyReport(SonyPadType type, const u8* data, size_t size) {
    SonyPadState out;
    if (!data || size < 5) return out;

    // Offsets of the stick axes and the first button byte, counting the
    // report ID byte at index 0 (see the header comment).
    size_t stick = 0;
    size_t btn = 0;
    const u8 id = data[0];
    if (type == SonyPadType::DualShock4) {
        if (id == 0x01) {
            stick = 1;
            btn = 5;
        } else if (id == 0x11) {
            stick = 3;
            btn = 7;
        } else {
            return out;
        }
    } else {
        if (id == 0x31) {
            stick = 2;
            btn = 9;
        } else if (id == 0x01) {
            stick = 1;
            // USB reports are 64 bytes with the button bytes after the
            // trigger/vendor/sequence bytes; the Bluetooth minimal
            // report is 10 bytes with the USB DualShock layout.
            btn = (size >= 64) ? 8 : 5;
        } else {
            return out;
        }
    }
    if (size < btn + 3 || size < stick + 2) return out;

    u16 b = 0;
    // D-pad hat switch, low nibble: 0=N 1=NE 2=E 3=SE 4=S 5=SW 6=W 7=NW.
    switch (data[btn] & 0x0F) {
    case 0: b |= Controllers::Up; break;
    case 1: b |= Controllers::Up | Controllers::Right; break;
    case 2: b |= Controllers::Right; break;
    case 3: b |= Controllers::Right | Controllers::Down; break;
    case 4: b |= Controllers::Down; break;
    case 5: b |= Controllers::Down | Controllers::Left; break;
    case 6: b |= Controllers::Left; break;
    case 7: b |= Controllers::Up | Controllers::Left; break;
    default: break; // 8+ neutral
    }
    const u8 face = data[btn];
    if (face & 0x10) b |= Controllers::C;     // Square -> C
    if (face & 0x20) b |= Controllers::A;     // Cross -> A
    if (face & 0x40) b |= Controllers::B;     // Circle -> B
    if (face & 0x80) b |= Controllers::X;     // Triangle -> 6-button X

    const u8 shoulder = data[btn + 1];
    if (shoulder & 0x01) b |= Controllers::Y;     // L1 -> 6-button Y
    if (shoulder & 0x02) b |= Controllers::Z;     // R1 -> 6-button Z
    if (shoulder & 0x0C) b |= Controllers::Mode;  // L2/R2 digital -> Mode
    const bool share = (shoulder & 0x10) != 0;
    const bool options = (shoulder & 0x20) != 0;
    if (share || options) b |= Controllers::Start;
    out.settingsChord = share && options;

    // Left stick as a d-pad (SY axis: 0 is up, as on the pad itself).
    const int lx = static_cast<int>(data[stick]) - 128;
    const int ly = static_cast<int>(data[stick + 1]) - 128;
    if (lx < -kStickDeadzone) b |= Controllers::Left;
    if (lx > kStickDeadzone) b |= Controllers::Right;
    if (ly < -kStickDeadzone) b |= Controllers::Up;
    if (ly > kStickDeadzone) b |= Controllers::Down;

    out.buttons = b;
    out.valid = true;
    return out;
}

} // namespace md
