#include "test_framework.h"
#include "hardware/controllers/controllers.h"

using namespace md;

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
