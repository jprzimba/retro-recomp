#pragma once
// Native game mods: extend the game through recompiler hooks instead of
// patching the ROM. See docs/ARCHITECTURE.md.
#include "common/types.h"
#include <functional>
#include <string>

namespace RetroRecomp {

	class Machine;

	// One row of the in-game EXTRAS screen. The host supplies the text and the
	// adjustment callback so the screen can show exactly the settings the host
	// knows about (the same ones as the F2 panel).
	struct ExtrasMenuItem {
		std::string label;
		std::string value;
	};

	struct ExtrasMenu {
		// Number of rows to display.
		std::function<int()> itemCount;
		// Text of row `index` (label and current value).
		std::function<ExtrasMenuItem(int index)> item;
		// Called when the user changes row `index` by `delta` (-1 or +1).
		std::function<void(int index, int delta)> adjust;
	};

	// Adds an EXTRAS entry below OPTIONS in the Shinobi III title menu.
	//
	// The title menu is a 68k state machine at ROM $774E. It draws "GAME" and
	// "OPTIONS" from the text stream at $90F8 with the ASCII font at $48E2 (font
	// tiles at VRAM $8000), keeps its cursor in work RAM $FF00FA and receives the
	// signed D-pad deltas in $FFF4E6 (vertical) and $FFF4E8 (horizontal). The mod
	// installs native hooks that
	//   * draw " EXTRAS" below OPTIONS while the OPTIONS text is on screen,
	//   * extend the cursor wrap from two entries to three,
	//   * position the cursor sprite for the third entry,
	//   * open a host-driven EXTRAS screen (an in-game page in the game's font,
	//     fed by `menu`) when the third entry is chosen.
	void installExtrasMod(Machine &machine, ExtrasMenu menu);

	// Same, for Golden Axe II: adds an EXTRAS entry below OPTIONS in the title
	// menu (1P PLAY / 2P PLAY / OPTIONS, plus the two-item variant without
	// "2P PLAY"). The GA2 menu keeps its cursor index in the byte at $FF07BB,
	// draws its text and cursor arrow as plane-B tiles ($E000) with the
	// $EC30/$EC38 stream routines, and dispatches the confirm button in the
	// wait loop at $C3B4. Selecting EXTRAS opens the same host-driven page,
	// drawn on plane B with the game's own font.
	void installGa2ExtrasMod(Machine &machine, ExtrasMenu menu);

	// Same, for Golden Axe I: adds an EXTRAS entry below OPTIONS in the mode
	// menu (ARCADE / BEGINNER / THE DUEL / OPTIONS). The GA1 menu keeps its
	// cursor index in the byte at $FFC1A1, draws text as plane-A tiles from
	// the font at tile $300, positions a cursor sprite from the same byte,
	// and dispatches the confirm button through a jump table at $3A2A. The
	// US and JP dumps share these addresses.
	void installGa1ExtrasMod(Machine &machine, ExtrasMenu menu);

	// Same, for 3 Ninjas Kick Back: adds an EXTRAS entry below OPTIONS in the
	// title menu (1 PLAYER / 2 PLAYER / OPTIONS). The menu is a chain of
	// per-item routines linked through the next-routine pointer at $FFFF0214
	// ($92D44/$92DAE/$92E0E for the three items, wrap included), reading the
	// combined pad-edge byte at $FFFF0211 (bit0 Up, bit1 Down, bits6-7 A/Start)
	// and drawing its cursor and text as 16px glyphs into the plane-B shadow
	// buffer at $FFFF0414 (font table at $93B3C, tile base word at $FFFF0206).
	// Selecting EXTRAS opens the same host-driven page, drawn into that buffer.
	void installNinjaExtrasMod(Machine &machine, ExtrasMenu menu);

	// Same, for Streets of Rage 2: adds an EXTRAS entry below OPTIONS in the
	// title menu (1 PLAYER / 2 PLAYERS / DUEL / OPTIONS). The menu tick at
	// $670A keeps its cursor word at $FFFC18, draws its text on plane B with
	// cell = $8760 + ASCII (routine $1AF2), reads pad edges at
	// $FFFC09/$FFFC0B, and dispatches confirms at $6878. Selecting EXTRAS
	// opens the same host-driven page, drawn on plane B.
	void installSor2ExtrasMod(Machine &machine, ExtrasMenu menu);

	// Same, for Streets of Rage: adds an EXTRAS entry below OPTIONS in the
	// mode-select menu (1 PLAYER / 2 PLAYERS / OPTIONS). The menu step at
	// $1104 keeps its cursor word at $FFB840, draws items on plane A with
	// raw font tile indices, and reads the P1 pad edge at $FFFFFC05.
	// Selecting EXTRAS opens the same host-driven page, drawn on plane A.
	void installSor1ExtrasMod(Machine &machine, ExtrasMenu menu);

	// Same, for Streets of Rage 3: adds an EXTRAS entry below BATTLE in
	// the mode-select menu (1 PLAYER / 2 PLAYERS / OPTIONS / BATTLE /
	// EXTRAS), leaving the original entries untouched. The menu tick at
	// $13D2C keeps its cursor word (index*2) at $FFF61E, draws items on
	// plane A with fixed-order font tiles $6B5-$6E7, and reads pad edges
	// at $FFF705/$FFF709. Selecting EXTRAS opens the same host-driven
	// page, drawn on plane A.
	void installSor3ExtrasMod(Machine &machine, ExtrasMenu menu);

	// Same, for Golden Axe III: adds an EXTRAS entry below OPTIONS in the title
	// menu (1P PLAY / 2P PLAY / VS MODE / OPTIONS). The GA3 menu tick is at
	// $14FBE, its cursor (word) at $FFF160 wrapped with ANDI #3 at $15028
	// (index 1 is skipped unless the mode byte at $FFF089 is $0D), text is
	// plane-A tiles whose tile index is the ASCII code, the cursor arrow is
	// tile $10 drawn at column 15 of the item row, and the confirm dispatch
	// at $14FE6 compares the cursor against the OPTIONS index 3. Selecting
	// EXTRAS opens the same host-driven page, drawn on plane A.
	void installGa3ExtrasMod(Machine &machine, ExtrasMenu menu);

} // namespace RetroRecomp
