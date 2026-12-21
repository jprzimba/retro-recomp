#include "test_framework.h"
#include "core/megadrive/hardware/controllers/controllers.h"
#include "core/megadrive/runtime/input.h"
#include "common/sony_pad.h"
#include "common/generic_pad.h"
#include "core/snes/input.h"
#include <vector>

using namespace RetroRecomp;

namespace {
// Build a HID report (including the report ID byte) with centred sticks
// and the given face/shoulder button bytes at the layout's offsets.
// Offsets are from the published DualShock 4 / DualSense layouts
// (Linux hid-playstation.c, psdevwiki): sticks first, then the face
// byte (hat + Square/Cross/Circle/Triangle in bits 4-7), then the
// shoulder byte (L1 R1 L2 R2 Share Options L3 R3).
std::vector<u8> makeReport(u8 id, size_t size, size_t stickOff, size_t btnOff,
                           u8 faceByte, u8 shoulderByte, u8 lx = 128, u8 ly = 128) {
    std::vector<u8> data(size, 0);
    data[0] = id;
    data[stickOff] = lx;
    data[stickOff + 1] = ly;
    data[btnOff] = faceByte;
    data[btnOff + 1] = shoulderByte;
    return data;
}

void expectAbstract(const SonyPadState& st, u32 expected) {
    EXPECT_TRUE(st.valid);
    EXPECT_EQ(st.abstract, expected);
}

void expectMd(const SonyPadState& st, u16 expected) {
    EXPECT_TRUE(st.valid);
    EXPECT_EQ(applySonyBindings(st.abstract, defaultInputBindings()), expected);
}
} // namespace

TEST(sony_ds4_usb_report_buttons_and_hat) {
    // USB report 0x01: sticks at 1, buttons at 5.
    const u8 hatNeutral = 0x08;
    auto cross = makeReport(0x01, 64, 1, 5, hatNeutral | 0x20, 0);
    expectAbstract(parseSonyReport(SonyPadType::DualShock4, cross.data(), cross.size()), SonyCross);
    expectMd(parseSonyReport(SonyPadType::DualShock4, cross.data(), cross.size()), Controllers::A);
    auto circle = makeReport(0x01, 64, 1, 5, hatNeutral | 0x40, 0);
    expectMd(parseSonyReport(SonyPadType::DualShock4, circle.data(), circle.size()), Controllers::B);
    auto square = makeReport(0x01, 64, 1, 5, hatNeutral | 0x10, 0);
    expectMd(parseSonyReport(SonyPadType::DualShock4, square.data(), square.size()), Controllers::C);
    auto triangle = makeReport(0x01, 64, 1, 5, hatNeutral | 0x80, 0);
    expectMd(parseSonyReport(SonyPadType::DualShock4, triangle.data(), triangle.size()), Controllers::X);
    // Hat diagonals and neutral.
    auto upRight = makeReport(0x01, 64, 1, 5, 0x01, 0);
    expectMd(parseSonyReport(SonyPadType::DualShock4, upRight.data(), upRight.size()),
             Controllers::Up | Controllers::Right);
    auto downLeft = makeReport(0x01, 64, 1, 5, 0x05, 0);
    expectMd(parseSonyReport(SonyPadType::DualShock4, downLeft.data(), downLeft.size()),
             Controllers::Down | Controllers::Left);
    auto neutral = makeReport(0x01, 64, 1, 5, hatNeutral, 0);
    expectMd(parseSonyReport(SonyPadType::DualShock4, neutral.data(), neutral.size()), 0);
    // Shoulders: L1/R1 are the 6-button Y/Z, trigger clicks are Mode.
    auto shoulders = makeReport(0x01, 64, 1, 5, hatNeutral, 0x01 | 0x02 | 0x04 | 0x08);
    expectMd(parseSonyReport(SonyPadType::DualShock4, shoulders.data(), shoulders.size()),
             Controllers::Y | Controllers::Z | Controllers::Mode);
}

TEST(sony_ds4_bluetooth_reports) {
    // BT minimal report 0x01 (10 bytes) uses the USB offsets.
    auto minimal = makeReport(0x01, 10, 1, 5, 0x08 | 0x20, 0x20);
    expectMd(parseSonyReport(SonyPadType::DualShock4, minimal.data(), minimal.size()),
             Controllers::A | Controllers::Start);
    // BT full report 0x11 shifts the payload by two bytes.
    auto full = makeReport(0x11, 78, 3, 7, 0x08 | 0x40, 0x01);
    expectMd(parseSonyReport(SonyPadType::DualShock4, full.data(), full.size()),
             Controllers::B | Controllers::Y);
}

TEST(sony_ds5_reports) {
    // USB report 0x01 (64 bytes): trigger/vendor/sequence bytes push
    // the buttons to offset 8.
    auto usb = makeReport(0x01, 64, 1, 8, 0x08 | 0x20, 0x02);
    expectMd(parseSonyReport(SonyPadType::DualSense, usb.data(), usb.size()),
             Controllers::A | Controllers::Z);
    // BT minimal report 0x01 (10 bytes): buttons at offset 5.
    auto btMin = makeReport(0x01, 10, 1, 5, 0x02, 0x10);
    expectMd(parseSonyReport(SonyPadType::DualSense, btMin.data(), btMin.size()),
             Controllers::Right | Controllers::Start);
    // BT full report 0x31: sticks at 2, buttons at 9.
    auto btFull = makeReport(0x31, 78, 2, 9, 0x04 | 0x80, 0x04);
    expectMd(parseSonyReport(SonyPadType::DualSense, btFull.data(), btFull.size()),
             Controllers::Down | Controllers::X | Controllers::Mode);
}

TEST(sony_settings_chord_and_stick_deadzone) {
    // Share+Options together is the Extras gesture; each alone is Start.
    auto share = makeReport(0x01, 64, 1, 5, 0x08, 0x10);
    auto st = parseSonyReport(SonyPadType::DualShock4, share.data(), share.size());
    EXPECT_TRUE(st.valid);
    EXPECT_FALSE(sonySettingsChord(st.abstract));
    EXPECT_EQ(applySonyBindings(st.abstract, defaultInputBindings()), Controllers::Start);
    auto chord = makeReport(0x01, 64, 1, 5, 0x08, 0x10 | 0x20);
    st = parseSonyReport(SonyPadType::DualShock4, chord.data(), chord.size());
    EXPECT_TRUE(sonySettingsChord(st.abstract));
    // L3+R3 (both stick clicks) is a second Extras gesture for all pads.
    auto l3 = makeReport(0x01, 64, 1, 5, 0x08, 0x40);
    st = parseSonyReport(SonyPadType::DualShock4, l3.data(), l3.size());
    EXPECT_TRUE(!sonySettingsChord(st.abstract));
    auto r3 = makeReport(0x01, 64, 1, 5, 0x08, 0x80);
    st = parseSonyReport(SonyPadType::DualShock4, r3.data(), r3.size());
    EXPECT_TRUE(!sonySettingsChord(st.abstract));
    auto bothSticks = makeReport(0x01, 64, 1, 5, 0x08, 0x40 | 0x80);
    st = parseSonyReport(SonyPadType::DualShock4, bothSticks.data(), bothSticks.size());
    EXPECT_TRUE(sonySettingsChord(st.abstract));

    // Left stick: centre and deadzone edge produce nothing, beyond it
    // produces d-pad directions (Y axis: 0 is up).
    auto centred = makeReport(0x01, 64, 1, 5, 0x08, 0, 128 + 32, 128 - 32);
    expectMd(parseSonyReport(SonyPadType::DualShock4, centred.data(), centred.size()), 0);
    auto pushed = makeReport(0x01, 64, 1, 5, 0x08, 0, 200, 40);
    expectMd(parseSonyReport(SonyPadType::DualShock4, pushed.data(), pushed.size()),
             Controllers::Right | Controllers::Up);
}

TEST(sony_custom_bindings_remap_actions) {
    // Cross bound to B instead of A, Circle unbound, PS button as Start.
    InputBindings custom = defaultInputBindings();
    custom.sonyMask[PA_A] = 0;
    custom.sonyMask[PA_B] = SonyCross;
    custom.sonyMask[PA_Start] = SonyPs;
    auto cross = makeReport(0x01, 64, 1, 5, 0x08 | 0x20, 0);
    const auto st = parseSonyReport(SonyPadType::DualShock4, cross.data(), cross.size());
    EXPECT_EQ(applySonyBindings(st.abstract, custom), Controllers::B);
    auto psDown = makeReport(0x01, 64, 1, 5, 0x08, 0);
    psDown[7] = 0x01; // system byte bit 0 (PS) at btn+2 = offset 7
    const auto stPs = parseSonyReport(SonyPadType::DualShock4, psDown.data(), psDown.size());
    EXPECT_EQ(applySonyBindings(stPs.abstract, custom), Controllers::Start);
    EXPECT_EQ(applySonyBindings(stPs.abstract, defaultInputBindings()), 0);
}

TEST(sony_unknown_reports_are_invalid) {
    auto wrongId = makeReport(0x02, 64, 1, 5, 0x08, 0);
    EXPECT_FALSE(parseSonyReport(SonyPadType::DualShock4, wrongId.data(), wrongId.size()).valid);
    auto ds5Id = makeReport(0x31, 78, 2, 9, 0x08, 0);
    EXPECT_FALSE(parseSonyReport(SonyPadType::DualShock4, ds5Id.data(), ds5Id.size()).valid);
    auto truncated = makeReport(0x01, 6, 1, 5, 0x08, 0);
    EXPECT_FALSE(parseSonyReport(SonyPadType::DualShock4, truncated.data(), truncated.size()).valid);
    EXPECT_FALSE(parseSonyReport(SonyPadType::DualSense, nullptr, 0).valid);
}

TEST(generic_directinput_pad_maps_buttons_pov_and_stick) {
    // Generic/parallel PlayStation-style pads expose buttons in DirectInput
    // order and a POV hat rather than a Sony HID report; the fallback maps
    // them into the same abstract button bits used by the PlayStation column.
    GenericGamepadState s;
    s.buttons = 1u << 0; // first button -> Square
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonySquare);
    s.buttons = 1u << 1; // Cross
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyCross);
    EXPECT_EQ(applySonyBindings(genericGamepadToSonyAbstract(s), defaultInputBindings()),
              Controllers::A);
    s.buttons = 1u << 2; // Circle
    EXPECT_EQ(applySonyBindings(genericGamepadToSonyAbstract(s), defaultInputBindings()),
              Controllers::B);
    s.buttons = 1u << 7; // R2 -> Mode on the Mega Drive default layout
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyR2);
    s.buttons = (1u << 8) | (1u << 9); // Share/Select + Options/Start
    EXPECT_TRUE(sonySettingsChord(genericGamepadToSonyAbstract(s)));
    s.buttons = 0;
    // POV hat cardinal and diagonal directions.
    s.pov = 0;
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyDpadUp);
    s.pov = 9000;
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyDpadRight);
    s.pov = 18000;
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyDpadDown);
    s.pov = 27000;
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyDpadLeft);
    s.pov = 4500;
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyDpadUp | SonyDpadRight);
    s.pov = 22500;
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyDpadDown | SonyDpadLeft);
    s.pov = -1;
    EXPECT_EQ(genericGamepadToSonyAbstract(s), 0u);
    // Left stick as d-pad with deadzone; negative Y is up.
    s.lx = -900;
    s.ly = -900;
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyDpadLeft | SonyDpadUp);
    s.lx = 250;
    s.ly = -250;
    EXPECT_EQ(genericGamepadToSonyAbstract(s), 0u);

    // Stateful polling applies press/release hysteresis so a stick hovering
    // near the deadzone edge does not chatter into repeated D-pad taps.
    u32 stickDirs = 0;
    s.lx = -320;
    s.ly = 0;
    EXPECT_TRUE((genericGamepadToSonyAbstract(s, &stickDirs) & SonyDpadLeft) != 0u);
    s.lx = -180; // still above the release threshold
    EXPECT_TRUE((genericGamepadToSonyAbstract(s, &stickDirs) & SonyDpadLeft) != 0u);
    s.lx = -100; // released
    EXPECT_EQ(genericGamepadToSonyAbstract(s, &stickDirs) & SonyDpadLeft, 0u);
    EXPECT_EQ(genericGamepadToSonyAbstract(s, &stickDirs), 0u);
}

TEST(generic_gamepad_matches_snes_physical_positions) {
    // Generic DirectInput pads expose the standard face order Square, Cross,
    // Circle, Triangle. With the physical-position SNES defaults, pressing the
    // physical bottom/right/left/top face buttons produces SNES B/A/Y/X:
    // Mega Man X jump on B (Cross) and dash on A (Circle), shoot on Y (Square);
    // MK2 low punch on B (Cross), low kick on A (Circle), high punch on Y
    // (Square) and high kick on X (Triangle).
    GenericGamepadState s;
    s.buttons = 1u << 0; // physical Square (left)
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonySquare);
    s.buttons = 1u << 1; // physical Cross (bottom)
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyCross);
    s.buttons = 1u << 2; // physical Circle (right)
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyCircle);
    s.buttons = 1u << 3; // physical Triangle (top)
    EXPECT_EQ(genericGamepadToSonyAbstract(s), SonyTriangle);

    const snes::SnesInputBindings snesBindings = snes::defaultSnesInputBindings();
    EXPECT_EQ(snesBindings.sonyMask[snes::SnesPA_A], static_cast<u32>(SonyCircle));
    EXPECT_EQ(snesBindings.sonyMask[snes::SnesPA_B], static_cast<u32>(SonyCross));
    EXPECT_EQ(snesBindings.sonyMask[snes::SnesPA_X], static_cast<u32>(SonyTriangle));
    EXPECT_EQ(snesBindings.sonyMask[snes::SnesPA_Y], static_cast<u32>(SonySquare));
    EXPECT_TRUE((SonySquare & snesBindings.sonyMask[snes::SnesPA_Y]) != 0);
    EXPECT_TRUE((SonyTriangle & snesBindings.sonyMask[snes::SnesPA_Y]) == 0);
    EXPECT_TRUE((SonyCross & snesBindings.sonyMask[snes::SnesPA_B]) != 0);
    EXPECT_TRUE((SonyCircle & snesBindings.sonyMask[snes::SnesPA_A]) != 0);
}
