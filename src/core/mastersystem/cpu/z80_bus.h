#pragma once
// Minimal bus interface the Master System Z80 frontend talks to. The SMS bus
// implements it (memory mapper, VDP, PSG, joypads); keeping it abstract means
// the CPU core can be tested with a plain memory stub.
#include "common/types.h"

namespace RetroRecomp::mastersystem {

	class Z80Bus {
	public:
		virtual ~Z80Bus() = default;
		virtual u8 read(u16 address) = 0;
		virtual void write(u16 address, u8 value) = 0;
		virtual u8 in(u16 port) = 0;
		virtual void out(u16 port, u8 value) = 0;
	};

} // namespace RetroRecomp::mastersystem
