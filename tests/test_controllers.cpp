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
