#include "test_framework.h"
#include "core/megadrive/hardware/controllers/controllers.h"

using namespace RetroRecomp;

TEST(controllers_idle_is_active_low_released) {
    Controllers c;
    c.reset();
    c.setButtons(0, 0);
    // TH=1: C/B and all directions released read high.
    c.writeData(0, 0x40);
    EXPECT_EQ(c.readData(0) & 0x3F, 0x3Fu);
    // TH=0: Start/A and Down/Up released read high; bits 3-2 read low
    // (Golden Axe's pad routine keys its 6-button detection on them).
    c.writeData(0, 0x00);
    EXPECT_EQ(c.readData(0) & 0x3F, 0x33u);
}

TEST(controllers_pressed_bits_read_low) {
    Controllers c;
    c.reset();
    c.setButtons(0, Controllers::Start | Controllers::A | Controllers::Right | Controllers::Down);
    c.writeData(0, 0x40);            // TH=1: C/B + directions
    u8 th1 = c.readData(0);
    EXPECT_EQ(th1 & Controllers::Right, 0u);  // bit3
    EXPECT_EQ(th1 & Controllers::Down, 0u);   // bit1
    EXPECT_EQ(th1 & Controllers::Left, static_cast<unsigned>(Controllers::Left));   // released -> high
    c.writeData(0, 0x00);            // TH=0: Start/A + Down/Up
    u8 th0 = c.readData(0);
    EXPECT_EQ(th0 & 0x20, 0u);       // Start pressed
    EXPECT_EQ(th0 & 0x10, 0u);       // A pressed
    EXPECT_EQ(th0 & 0x01, 1u);       // Up released
}

TEST(controllers_six_button_third_phase) {
    // The 6-button extension: after two TH cycles the TH=1 read
    // returns Z/Y/X/Mode on bits 5-2 with bits 1-0 low (the detection
    // signature). Street Fighter II: Special Champion Edition maps
    // its punches there; without this phase X/Y/Z never reach the game.
    Controllers c;
    c.reset();
    c.setSixButton(0, true);
    c.setButtons(0, Controllers::X | Controllers::Mode | Controllers::Up);
    c.writeData(0, 0x40);
    EXPECT_EQ(c.readData(0) & 0x3F, 0x3Eu); // phase 1: Up pressed (bit0 low)
    c.writeData(0, 0x00);
    EXPECT_EQ(c.readData(0) & 0x3F, 0x32u); // phase 2: Start/A released, Up low
    c.writeData(0, 0x40);
    EXPECT_EQ(c.readData(0) & 0x3F, 0x3Eu); // phase 1 again (counter=1)
    c.writeData(0, 0x00);
    EXPECT_EQ(c.readData(0) & 0x3F, 0x32u); // phase 2 (counter=2)
    c.writeData(0, 0x40);
    const u8 third = c.readData(0);
    EXPECT_EQ(third & 0x20, 0x20u); // Z released
    EXPECT_EQ(third & 0x10, 0x10u); // Y released
    EXPECT_EQ(third & 0x08, 0u);    // X pressed
    EXPECT_EQ(third & 0x04, 0u);    // Mode pressed
    EXPECT_EQ(third & 0x03, 0u);    // 6-button signature: bits 1-0 low

    // A 3-button pad (sixButton off) repeats phase 1 on the third
    // read: directions in bits 1-0, no Z/Y/X/Mode.
    Controllers c3;
    c3.reset();
    c3.setButtons(0, Controllers::X | Controllers::Up);
    c3.writeData(0, 0x40);
    (void)c3.readData(0);
    c3.writeData(0, 0x00);
    (void)c3.readData(0);
    c3.writeData(0, 0x40);
    (void)c3.readData(0);
    c3.writeData(0, 0x00);
    (void)c3.readData(0);
    c3.writeData(0, 0x40);
    EXPECT_EQ(c3.readData(0) & 0x3F, 0x3Eu);
}

TEST(controllers_six_button_th_timeout_resets_between_polls) {
    // Genuine 6-button pads reset the phase counter when TH has not
    // changed for ~1.5 ms (~11500 cycles at 7.67 MHz), so a game
    // polling once per frame (~128k cycles apart) never reaches the
    // third phase. Without the timeout the counter free-runs across
    // polls and every third TH=1 read returns the phase-3 signature
    // (bits 1-0 low), which a 3-button game decodes as phantom
    // Up+Down: 16 Ton's help pages changed on their own in the
    // hosted build (6-button pad by default) while headless runs
    // (3-button pad) stayed put.
    Controllers c;
    c.reset();
    c.setSixButton(0, true);
    c.setButtons(0, Controllers::Up | Controllers::X);
    // One poll: TH=1 (directions), TH=0 (Start/A), TH=1 (directions).
    auto poll = [&](u64 t0) {
        c.writeData(0, 0x40, t0);
        (void)c.readData(0, t0 + 10);
        c.writeData(0, 0x00, t0 + 20);
        (void)c.readData(0, t0 + 30);
        c.writeData(0, 0x40, t0 + 40);
        return c.readData(0, t0 + 50);
    };
    // Polls a frame apart (128k cycles > the 1.5 ms timeout): the
    // TH=1 read is always the normal first phase (Up pressed, Down
    // released), never the phase-3 signature with bits 1-0 low.
    EXPECT_EQ(poll(0) & 0x3Fu, 0x3Eu);
    EXPECT_EQ(poll(128000) & 0x3Fu, 0x3Eu);
    EXPECT_EQ(poll(256000) & 0x3Fu, 0x3Eu);
    EXPECT_EQ(poll(384000) & 0x3Fu, 0x3Eu);
    // A read long after the last TH edge also times out first.
    EXPECT_EQ(c.readData(0, 512000) & 0x3Fu, 0x3Eu);
    // Rapid back-to-back polls (all edges within the timeout) still
    // walk the counter to the third phase, as a 6-button detection
    // sequence inside one poll does on hardware.
    (void)poll(600000);
    c.writeData(0, 0x00, 600060);
    (void)c.readData(0, 600070);
    c.writeData(0, 0x40, 600080);
    const u8 third = c.readData(0, 600090);
    EXPECT_EQ(third & 0x03, 0u); // phase 3: bits 1-0 = 0 (signature)
    EXPECT_EQ(third & 0x08, 0u); // X pressed
}
