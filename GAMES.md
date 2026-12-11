# Supported Games

Games with a verified dump in this repository. Identification is by ROM
SHA-256 (`src/common/game_id.cpp`, `identifyGame`), never by file name, so a
renamed or relocated ROM still gets the right per-game treatment. Any other
Mega Drive ROM still recompiles and runs through the generic pipeline, but
it is treated as unknown and carries no compatibility guarantee.

Accepted images: raw `.bin`/`.md`/`.gen` dumps and SMD dumps (`.smd`:
512-byte header plus 16 KB odd/even-interleaved blocks), which are
converted to the raw image on load, so hashing and GameId identification
see the same bytes as the raw dump.

| Game | ROM SHA-256 | Size | Status |
|---|---|---|---|
| Shinobi III: Return of the Ninja Master (JP: The Super Shinobi II) | `e0c50ed80fa1b75325344c2260a26841936d077e2ae1689c2522e3cc484739e3` | 1,048,576 bytes (MK-1136, region U) | **Playable.** Title → OPTIONS → Round 1 (forest, lava cavern, waterfall cavern) → Round 1 boss, verified in game and by input-movie replay; 40,000+ frames without resetting. Rounds 2–8 and the ending are not yet validated. Audio is functional; timbre is approximate (see `docs/COMPATIBILITY.md`). |
| Sonic the Hedgehog | `1b7f6635bd713f37f3c2f44f302b872c2e3c5f56e63637918dad4637146900fd` | 524,288 bytes (GM 00004049-01, region JUE) | **Booting, visuals and audio correct at the start.** SEGA screen (including the voiced "SEGA!" sample), title screen and the start of Green Hill Zone render with correct colours and play music/DAC drums, matching the Kega Fusion 3.64 reference. Gameplay past the Green Hill start area is not yet validated. |
| Sonic the Hedgehog 2 | `07329f4561044a504923eb0742894485c61fc42ebb0891eebff247ca2e086d61` | 1,048,576 bytes (GM 00001051-00, region JUE) | **Booting, visuals and audio correct at the start, including the attract demo.** SEGA screen (voice plays), title screen, idle attract demo (interlace double-resolution split screen, Emerald Hill → Chemical Plant card/level) and 1P Emerald Hill gameplay render and play music/DAC correctly, verified against Kega Fusion 3.64 captures/savestates. Later zones are not yet validated. |
| Sonic the Hedgehog 3 | `d6404843c5ba32486f4c8c744acb7e1932069376960d886b1de37969787d3f9c` | 2,097,152 bytes (region U) | **Booting and rendering correctly, including the attract demo.** SEGA screen (voice plays at the correct pitch/rate), title screen and attract demo (Angel Island → Marble Garden) render correctly; long WAV captures measure title/demo music tempos matching Kega Fusion 3.64 throughout the attract cycle (defects 28-29). Later zones are not yet validated. |
| Sonic & Knuckles | `6e12e6b33c26ebfcd0be433251d21cf6284eafe9f71b027bda3767ae59affec1` | 2,097,152 bytes (GM MK-1563 -00, region JUE) | **Booting standalone correctly.** With the lock-on window at $200000+ reading open bus (no lower cartridge), the boot lock-on checks take the standalone path (defect 31) and the game reaches the title screen instead of the "NO WAY!" screen. Lock-on combined play (Sonic 3 & Knuckles dumps) is not yet validated. |
| Golden Axe | `75613dde5ae0cc9d16ed5110c3e353bf73f1fabc5656af6165deecd93585df4b` | 524,288 bytes | **Booting and rendering correctly through player select into Stage 1.** Title screen, main menu, attract demo and the SELECT PLAYER screen (all three characters — see defect 32) match Kega Fusion 3.64 captures; confirming a character plays the story intro and proceeds unaided into Stage 1 gameplay (defects 33-34), with walking, enemy encounters, combat, camera scroll and the A/B/C buttons (attack/jump/magic) verified. An **EXTRAS** entry below OPTIONS (host settings page, drawn with the GA1 font) is installed by native hook for this ROM and for the JP dump (`f141e794…7905`, GM 00054018-00, identical menu code). Later stages are not yet validated. |
| Golden Axe II | `5fb310a3b4f25121d4340ad9e7d1ca8a305032d74a6a14b151d6911e41dd1005` | 524,288 bytes (GM 00001122-00) | **Booting and rendering correctly through the title menu into Stage 1.** SEGA logo, all four story pages, title screen, attract demo and Stage 1 gameplay (Start → NORMAL GAME → character select → stage) match Kega Fusion 3.64 captures and VRAM dumps (defect 35). An **EXTRAS** entry below OPTIONS (same host settings page as Shinobi III, drawn with the GA2 font) is installed by native hook for this exact ROM. Later stages are not yet validated. |
| Golden Axe III | `9b6794865f9af5f45c1fbe5bbb74b248dda3c7042203bd2b0a7ce07a686c8f82` | 1,048,576 bytes | **Booting and rendering correctly through the title menu.** SEGA logo, story/intro sequence, title screen (logo, PRESS START, 1P/2P/VS/OPTIONS menu) and attract demo match Kega Fusion 3.64 captures and savestates (defect 36). An **EXTRAS** entry below OPTIONS (same host settings page, drawn with the GA3 font) is installed by native hook for this exact ROM. Gameplay past the title/attract screens is not yet validated. |

See `docs/COMPATIBILITY.md` for the measured compatibility evidence and the
defects found (and fixed) while bringing each game up.
