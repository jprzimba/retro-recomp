#pragma once
// Optional in-memory game fixes applied only to exact verified ROM dumps.
// The ROM on disk and the embedded SNESROM1 trailer are never modified; the
// runtime copy is patched before the machine maps and executes it.
#include "core/snes/rom.h"

namespace RetroRecomp::snes {

	// SHA-256 of the verified Street Fighter Alpha 2 (USA) dump.
	inline constexpr const char* kSfa2UsaSha256 = "910a29f834199c63c22beddc749baba746da9922196a553255deade59f4fc127";

	// Optional "Apply Patches" set for the exact Street Fighter Alpha 2 (USA)
	// dump. It applies:
	//  - the selective SPC700 fast-upload patch ported from
	//    gufranco/snes-street-fighter-alpha-2-nochip asm/spc-fast-upload.asm
	//    (MIT): only the bulk uploader at $C7:0452 uses three bytes per
	//    handshake, 17 H/V-blank throttle gates become NOPs, and the SPC700
	//    receiver at $0EC9 is faster; the other six uploaders and the S-SMP IPL
	//    keep the stock one-byte protocol so every audio path keeps working;
	//  - the four Sodom name corrections from the same project's gamefixes.py
	//    (life bar, select, VS and VS results screens), changing the USA
	//    build's KATANA plate/text to SODOM.
	// Only the S-DD1 MMC bank $C7 (volatile, excluded from the persistent .snc
	// cache) and fixed game data tables are touched, so converted builds stay
	// compatible without re-conversion. Returns true when ROM matched and patched.
	bool applySfa2Patches(SnesRom &rom);

} // namespace RetroRecomp::snes
