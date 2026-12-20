# SNES games — validation list

**Scope:** this is the Super Nintendo platform's game list, mirroring the
evidence standard of the Mega Drive's `GAMES.md` (`AGENTS.md` §8). Every
entry states what is actually implemented and measured; "planned" means the
game has not completed the evidence standard (native pipeline run, headless
frames, control metrics, audio/JIT checks and Snes9x comparison). No SNES game
is supported today — see `docs/SNES.md`.

## Status legend

| Status | Meaning |
|---|---|
| **Planned** | ROM known to the project and still in development; container/CPU/JIT evidence may exist, but the game has no complete gameplay, audio and Snes9x evidence |
| **Validated** | Recompiled and gameplay-validated with headless frames, control diffs, audio/JIT checks and Snes9x pixel comparison |

## Games

References for rows 6-13, 17-31 and 33-34 were captured or inspected
alongside the official Snes9x 1.63 libretro core (`1.63 af870e0`) driven
headlessly (no GUI/desktop automation); rows 32 and 35-36 follow the
maintainer's direct playable validation on the current core, alongside row
32's DSP-1/Snes9x title/menu/race captures (`docs/SNES_MARIO_KART_NOTES.md`).
Rows 1-5 retain the evidence recorded in their original batches. The maintainer
personally validated every dump currently in `roms/` (including the new
DSP-1 and Super FX/GSU titles and the Super Mario World engine hacks) in
addition to the automated checks; the SNES platform itself remains
experimental/planned and this list distinguishes validated titles from a
platform support claim. Rows 15-16
(Mega Man X2/X3, Capcom Cx4) and row 14 (Donkey Kong Country 3) were compiled
and validated separately by the maintainer; the Street Fighter rows 17-21 add
HDMA/NMI/raster/S-DD1 fixes recorded in their linked notes. Rows 22-29 are
additional Super Street Fighter II - The New Challengers region, translation
and hack dumps validated in `docs/SNES_SSF2NC_NOTES.md` together with the
shared hardware interrupt-entry cycle fix that stabilizes their bottom
letterbox row. The ninth dump of that batch, `(E) [b1].smc`, is a malformed
overdump (two mid-image 512-byte inserts shifting the upper banks) that fails
in both our core and Snes9x and is therefore not listed as working. Row 30 validates `Super Mario All-Stars (U) [!]` (all
four compilation games reach their first levels with working controls,
Snes9x 1.63 static-frame parity and active audio, `docs/SNES_SMAS_NOTES.md`);
that batch also fixed the manual `$4016/$4017` serial controller shift state
after auto-joypad so menu/gameplay input routing matches Snes9x. Row 31 is the
experimental Super FX/GSU-2 baseline (`docs/SNES_YOSHIS_ISLAND_NOTES.md`):
the title/file-select art matches Snes9x within RGB565 rounding and the game
reaches controllable Level 1-1; it remains Planned with residual cloud and
foreground animation phase differences. Row 32 adds the experimental DSP-1
baseline (`docs/SNES_MARIO_KART_NOTES.md`); rows 33-34 run on the same
experimental Super FX/GSU baseline as Star Fox (Super FX/GSU-1 type `$13`)
and Star Fox 2 (Beta), and rows 35-36 are Super Mario World engine hacks
validated with the SMW pipeline. All are marked validated by maintainer
play-testing in the current `roms/` folder. Row 21
also has an optional exact-ROM-gated **Apply Patches** setting that shortens
the retail SPC700 pre-fight sample upload pause and corrects the Sodom name
shown as KATANA on the life bar/select/VS/results screens
(`docs/SNES_SFA2_NOTES.md`).
RGB565 output from the reference means unchanged RGB888 frames can differ by
1-2 in expanded channels; static-scene "pixel-identical" notes use that
rounding (or report no pixels differ by >4).
Numeric WAV peak/RMS captures taken before the full-scale BRR/Gaussian DSP fix
(rows 1-5 and the pre-fix figures kept in history) are historical: their voice
levels are about half the current DSP output. Current-batch post-fix
measurements are marked in rows 6-13 and 17-30 and `docs/SNES_AUDIO.md`.

1 - Super Mario World
2 - Contra III: The Alien Wars
3 - Super Castlevania IV
4 - Chrono Trigger
5 - Super Metroid
6 - Mega Man X
7 - Mortal Kombat
8 - Mortal Kombat II
9 - Mortal Kombat 3
10 - Ultimate Mortal Kombat 3
11 - F-Zero
12 - Donkey Kong Country
13 - Donkey Kong Country 2
14 - Donkey Kong Country 3: Dixie Kong's Double Trouble
15 - Mega Man X2
16 - Mega Man X3
17 - Street Fighter II: The World Warrior
18 - Street Fighter II Turbo: Hyper Fighting
19 - Street Fighter II - The New
20 - Street Fighter II - Fight Again
21 - Street Fighter Alpha 2
22 - Super Street Fighter II - The New Challengers (E) [f1]
23 - Super Street Fighter II - The New Challengers (E) [T+Ita0.93_blitz]
24 - Super Street Fighter II - The New Challengers (E) [T+Spa095_Juanjo]
25 - Super Street Fighter II - The New Challengers (E) [T+Spa100_Chilensis]
26 - Super Street Fighter II - The New Challengers (J)
27 - Super Street Fighter II - The New Challengers (U) [h1]
28 - Super Street Fighter II - The New Challengers (U) [T+Fre]
29 - Super Street Fighter II - The New Challengers (U)
30 - Super Mario All-Stars (U) [!]
31 - Super Mario World 2: Yoshi's Island (U)
32 - Super Mario Kart (U) [!]
33 - Star Fox (U) (V1.2) [!]
34 - Star Fox 2 (Beta)
35 - Super Mario World Hell Edition [h1]
36 - Super Mario World Winter [h1]

Rows 22-29 are the working `.smc` dumps from the nine-ROM Super Street
Fighter II - The New Challengers batch documented in
`docs/SNES_SSF2NC_NOTES.md`. The batch's remaining dump,
`Super Street Fighter II - The New Challengers (E) [b1].smc`, is a malformed
bad dump (mid-image 512-byte inserts and corrupted upper banks) that fails in
both Retro Recomp and Snes9x; it is documented in those notes and intentionally
not listed as working.

Row 31 is `roms/Super Mario World 2 Yoshi's Island.smc` (2 MiB LoROM,
cartridge type `$15` Super FX 2/GSU-2, SHA-256
`bd763c1a56365c244be92e6cffefd318780a2a19eda7d5baf1c6d5bd6c1b3e06`), converted
and validated headlessly to the title, file menu, intro story pages and
controllable Level 1-1 (idle/jump/Right movement and in-level tutorial
triggers) with 0 JIT compile failures and active SPC700/S-DSP audio. Title
logo/island rows 112..223 match Snes9x 1.63 within RGB565 rounding (0 pixels
>4, max delta 2); residual full-frame differences are animated cloud/particle
phase. The experimental GSU baseline, HDMA late-enable timing fix and
remaining scope limits are in `docs/SNES_YOSHIS_ISLAND_NOTES.md`.

Row 32 is `roms/Super Mario Kart (U) [!].smc` (512 KiB HiROM FastROM,
cartridge type `$05` DSP-1, SHA-256
`2ada8919688087be60a6a48cace8f877add60c45d2e5d09e2442faa55be62a49`), converted
and validated through the DSP-1 baseline: Nintendo logo -> title -> 1P/2P
menu -> GP/Time Trial/class select -> character select -> 50cc class ->
Mushroom Cup race, with active SPC700/S-DSP audio and the maintainer's
controller validation (Start confirms character select and the race entry).
The menu/race flow, Snes9x comparisons and DSP-1 scope limits are in
`docs/SNES_MARIO_KART_NOTES.md`.

Rows 33-34 (`Star Fox (U) (V1.2) [!].smc`, SHA-256
`82e39dfbb3e4fe5c28044e80878392070c618b298dd5a267e5ea53c8f72cc548`,
Super FX/GSU-1 cartridge type `$13`, and `Star Fox 2 (Beta).smc`, SHA-256
`0d99786599912b6ac9abd4bf1d0d64748c108cd265472c3017a6cac2166ae285`, also type
`$13`) are maintainer-validated on the experimental Super FX/GSU baseline.
Rows 35-36 (`Super Mario World Hell Edition [h1].smc`, SHA-256
`c028a868acf280318ec719ca49ffaaf19c33c10522787fa1615064a13b13ae69`, and
`Super Mario World Winter [h1].smc`, 1 MiB with a 512-byte copier header
stripped, SHA-256
`d38a525442df51dbfd5b086e4071aa37ec19ebb772462fb346c8f938712d10cf`, 1 MiB
LoROM cart type `$02`) are maintainer-validated Super Mario World engine hacks
on the standard 65C816/PPU/APU pipeline (2 KiB SRAM).

## Evidence expected before an entry becomes "Validated"

For each game, once the SNES pipeline is complete, the entry must record:

1. Static analysis status (complete/incomplete, unsupported sites) and
   recompile result (blocks, native bytes).
2. First playable scene with an exact input script and same-frame
   baseline-vs-held-input control metrics (diff bbox/pixel count).
3. Exceptions/freezes/glitches inspected with SNES diagnostics.
4. Audio probe (channels, peak/RMS, dropped samples) and JIT-vs-interpreter
   equivalence (block/frame diff and interpreter capture).
5. Snes9x reference comparison (`C:\Games\Emuladores\snes9x`) with captures
   under `build/`.

Entries are added to this list (and only this list) as that evidence is
collected; `docs/COMPATIBILITY.md` and `GAMES.md` remain Mega Drive-only.
