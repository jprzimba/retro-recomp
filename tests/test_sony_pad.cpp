#include "test_framework.h"
#include "hardware/controllers/controllers.h"
#include "runtime/sony_pad.h"
#include <vector>

using namespace md;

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

void expectButtons(const SonyPadState& st, u16 expected) {
    EXPECT_TRUE(st.valid);
    EXPECT_EQ(st.buttons, expected);
}
} // namespace

TEST(sony_ds4_usb_report_buttons_and_hat) {
    // USB report 0x01: sticks at 1, buttons at 5.
    const u16 hatNeutral = 0x08;
    auto cross = makeReport(0x01, 64, 1, 5, hatNeutral | 0x20, 0);
    expectButtons(parseSonyReport(SonyPadType::DualShock4, cross.data(), cross.size()),
                  Controllers::A);
    auto circle = makeReport(0x01, 64, 1, 5, hatNeutral | 0x40, 0);
    expectButtons(parseSonyReport(SonyPadType::DualShock4, circle.data(), circle.size()),
                  Controllers::B);
    auto square = makeReport(0x01, 64, 1, 5, hatNeutral | 0x10, 0);
    expectButtons(parseSonyReport(SonyPadType::DualShock4, square.data(), square.size()),
                  Controllers::C);
    auto triangle = makeReport(0x01, 64, 1, 5, hatNeutral | 0x80, 0);
    expectButtons(parseSonyReport(SonyPadType::DualShock4, triangle.data(), triangle.size()),
                  Controllers::X);
    // Hat diagonals and neutral.
    auto upRight = makeReport(0x01, 64, 1, 5, 0x01, 0);
    expectButtons(parseSonyReport(SonyPadType::DualShock4, upRight.data(), upRight.size()),
                  Controllers::Up | Controllers::Right);
    auto downLeft = makeReport(0x01, 64, 1, 5, 0x05, 0);
    expectButtons(parseSonyReport(SonyPadType::DualShock4, downLeft.data(), downLeft.size()),
                  Controllers::Down | Controllers::Left);
    expectButtons(parseSonyReport(SonyPadType::DualShock4,
                                    makeReport(0x01, 64, 1, 5, hatNeutral, 0).data(), 64),
                  0);
    // Shoulders: L1/R1 are the 6-button Y/Z, trigger clicks are Mode.
    auto shoulders = makeReport(0x01, 64, 1, 5, hatNeutral, 0x01 | 0x02 | 0x04 | 0x08);
    expectButtons(parseSonyReport(SonyPadType::DualShock4, shoulders.data(), shoulders.size()),
                  Controllers::Y | Controllers::Z | Controllers::Mode);
}

TEST(sony_ds4_bluetooth_reports) {
    // BT minimal report 0x01 (10 bytes) uses the USB offsets.
    auto minimal = makeReport(0x01, 10, 1, 5, 0x08 | 0x20, 0x20);
    expectButtons(parseSonyReport(SonyPadType::DualShock4, minimal.data(), minimal.size()),
                  Controllers::A | Controllers::Start);
    // BT full report 0x11 shifts the payload by two bytes.
    auto full = makeReport(0x11, 78, 3, 7, 0x08 | 0x40, 0x01);
    expectButtons(parseSonyReport(SonyPadType::DualShock4, full.data(), full.size()),
                  Controllers::B | Controllers::Y);
}

TEST(sony_ds5_reports) {
    // USB report 0x01 (64 bytes): trigger/vendor/sequence bytes push
    // the buttons to offset 8.
    auto usb = makeReport(0x01, 64, 1, 8, 0x08 | 0x20, 0x02);
    expectButtons(parseSonyReport(SonyPadType::DualSense, usb.data(), usb.size()),
                  Controllers::A | Controllers::Z);
    // BT minimal report 0x01 (10 bytes): buttons at offset 5.
    auto btMin = makeReport(0x01, 10, 1, 5, 0x02, 0x10);
    expectButtons(parseSonyReport(SonyPadType::DualSense, btMin.data(), btMin.size()),
                  Controllers::Right | Controllers::Start);
    // BT full report 0x31: sticks at 2, buttons at 9.
    auto btFull = makeReport(0x31, 78, 2, 9, 0x04 | 0x80, 0x04);
    expectButtons(parseSonyReport(SonyPadType::DualSense, btFull.data(), btFull.size()),
                  Controllers::Down | Controllers::X | Controllers::Mode);
}

TEST(sony_settings_chord_and_stick_deadzone) {
    // Share+Options together is the Extras gesture; each alone is Start.
    auto share = makeReport(0x01, 64, 1, 5, 0x08, 0x10);
    auto st = parseSonyReport(SonyPadType::DualShock4, share.data(), share.size());
    EXPECT_TRUE(st.valid);
    EXPECT_FALSE(st.settingsChord);
    EXPECT_EQ(st.buttons, Controllers::Start);
    auto chord = makeReport(0x01, 64, 1, 5, 0x08, 0x10 | 0x20);
    st = parseSonyReport(SonyPadType::DualShock4, chord.data(), chord.size());
    EXPECT_TRUE(st.settingsChord);

    // Left stick: centre and deadzone edge produce nothing, beyond it
    // produces d-pad directions (Y axis: 0 is up).
    auto centred = makeReport(0x01, 64, 1, 5, 0x08, 0, 128 + 32, 128 - 32);
    expectButtons(parseSonyReport(SonyPadType::DualShock4, centred.data(), centred.size()), 0);
    auto pushed = makeReport(0x01, 64, 1, 5, 0x08, 0, 200, 40);
    expectButtons(parseSonyReport(SonyPadType::DualShock4, pushed.data(), pushed.size()),
                  Controllers::Right | Controllers::Up);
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
