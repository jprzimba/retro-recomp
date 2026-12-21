#include "core/psx/hardware/io/digital_controller.h"

#include "core/psx/psx_types.h"

namespace RetroRecomp::psx::io {

	u8 DigitalController::read(u8 val) {
		switch (m_read_idx) {
			case 0:
				if (val == 0x01) { // 01h  Hi-Z  Controller Access (unlike 81h=Memory Card access), dummy response
					advance();
					return 0xFF; // invalid request
				}
				return 0xFF;
			case 1:
				if (val == 0x42) { // 42h  idlo  Receive ID bit0..7 (variable) and Send Read Command (ASCII "B")
					advance();
					return 0x41; // 5A41h=Digital Pad         (or analog pad/stick in digital mode; LED=Off)
				}
				reset();
				return 0xFF; // invalid request
			case 2: {
				advance();
				return 0x5A; // TAP  idhi  Receive ID bit8..15 (usually/always 5Ah)
			}
			case 3: {
				advance();
				const u8 buttons0 = static_cast<u8>(m_buttons.byte[0] & ~m_buttons_pressed_latch.byte[0]);
				m_buttons_pressed_latch.byte[0] = 0;
				return buttons0;
			}
			case 4: {
				reset();
				// Apply any short-press latch to the second byte too.
				const u8 buttons1 = static_cast<u8>(m_buttons.byte[1] & ~m_buttons_pressed_latch.byte[1]);
				m_buttons_pressed_latch.byte[1] = 0;
				return buttons1;
			}
			default:
				return 0xFF; // Invalid read index
		}
	}

	void DigitalController::update_button(u8 button_index, bool was_pressed) {
		if (button_index >= 16) {
			return;
		}
		const u16 bit = static_cast<u16>(1u << button_index);
		if (was_pressed) {
			m_buttons.word = static_cast<u16>(m_buttons.word & ~bit);
			m_buttons_pressed_latch.word = static_cast<u16>(m_buttons_pressed_latch.word | bit);
		} else {
			m_buttons.word = static_cast<u16>(m_buttons.word | bit);
		}
	}

} // namespace io
