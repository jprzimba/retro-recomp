# Compatibility Report

This report records measured evidence, not aspirations.

## Scope

This is the compatibility evidence for Retro Recomp's first and currently
only implemented platform: the Sega Mega Drive. Every defect, game, and
measurement below is Mega Drive evidence. Retro Recomp's goal is to add
more retro platforms (see `docs/ROADMAP.md`, Phase 9); no other platform is
implemented or validated yet, so no other platform appears in this report.
A future platform's evidence will be recorded in its own clearly labelled
section or document, to the same standard (test, trace, or measured output
— never aspiration).

## ROM

| Field | Value |
|---|---|
| File | `Shinobi III.bin` |
| Size | 1,048,576 bytes |
| SHA-256 | `e0c50ed80fa1b75325344c2260a26841936d077e2ae1689c2522e3cc484739e3` |
| System | SEGA GENESIS |
| Domestic title | THE SUPER SHINOBI 2 |
| International title | SHINOBI 3 RETURN OF THE NINJA MASTER |
| Serial | MK-1136 |
| Region | U |
| Header checksum | `0C42` |
| Computed checksum | `0C42` |
| Reset entry | `$000320` |
| Initial SP | `$00000000` |

The ROM file is copyrighted and is not distributed with the project. The initial
stack pointer in the vector table is zero; the boot stub sets up its own stack and
the game later installs `$FFFFxxxx` stack pointers.

## Static analysis

`retrotool analyze` on this image:

- 1,664 instructions
- 298 basic blocks
- 5,802 code bytes marked (0.55% of the image)
- 1 indirect jump site
- 0 unsupported instructions
- 0 truncated instructions
- Analysis status: **COMPLETE** (for the statically discoverable subset)

Top mnemonics: MOVE, Bcc, JSR, MOVEQ, LEA, RTS, TST, DBcc, BRA, NOP, BTST,
MOVEA, CMPI, ADD, SUBQ.

The low static coverage is expected: the reset stub and init code use computed
jumps (`JSR (A6)` at `$000508`, target loaded from work RAM) and many routines are
only reachable through runtime dispatch. The JIT discovers these at runtime; a
16,000-frame run compiles about 2,000 distinct blocks (~400 KB of x64 code).

## Instruction support evidence

Implemented and exercised by decoding/analysis and by the running game:

- MOVE/MOVEA/MOVEQ/MOVEM/MOVEP, MOVE SR/CCR/USP
- ADD/SUB/CMP/AND/OR/EOR with all EA forms used by the ROM
- ADDA/SUBA/CMPA in word and long forms
- ADDI/SUBI/ANDI/ORI/EORI/CMPI, ADDQ/SUBQ, ADDX/SUBX
- NEG/NEGX/NOT/CLR/TST/EXT/SWAP, MULU/MULS/DIVU/DIVS
- ABCD/SBCD/NBCD/TAS, bit operations (static and register-indexed)
- all shift/rotate register/memory forms
- branches, DBcc, Scc, JSR/JMP/RTS/RTE/RTR, LINK/UNLK/PEA/LEA
- TRAP/STOP/CHK/EXG
- ORI/ANDI/EORI to CCR and SR (used by the asset decompressor)
- MOVE to CCR is used by the ROM at `$004000` and is implemented.

Unsupported on this core:

- CHK.L (68020)
- line-A and line-F traps
- 68020+ long branches, MOVEC, RTD
- 68020 full-format indexed extensions (accepted partially but not claimed)

No unsupported opcode was reported by static analysis of this ROM, and a runtime
scan of every executed instruction site found no undecodable instruction.

## Decoder defects found and fixed

The initial presentation problems were instruction-decoding bugs, not rendering.

1. **MOVEM extension-word order.** The 68000 places the register-list mask before
   the effective-address extension words (`4C F9 00 FF 00 00 FD 3A` is
   `MOVEM.L $0000FD3A,D0-D7`). The decoder read them in the opposite order, so
   `$00FDF2` loaded garbage into D0-D7/A2-A7, destroyed A7 and made `RTS` restart
   the machine. Capstone 5.0 was used as an independent reference.
2. **Dynamic bit operations.** `BTST/BCHG/BCLR/BSET Dn,<ea>` only matched when the
   bit index register was D0; every other index register was undecodable and
   raised a spurious vector 4 (`BTST D3,D6` at `$0096BA`).
3. **ADDX/SUBX/CMPM overlapped with ADDA/SUBA/CMPA.L.** The opcode masks ignored
   the `opmode` field, so `ADDA.L A6,A0` (`$D1CE`) executed as `ADDX.L -(A6),-(A0)`,
   which wrote through a predecremented address and corrupted RAM. The same
   collision existed for `SUBA.L` and `CMPA.L`. The VDP DMA queue routine at
   `$002B9A` uses these, so the corruption surfaced as a bogus `RTS` to `$00045A`
   followed by a full RAM clear.
4. **ORI/ANDI/EORI to SR/CCR** decoded but were not lowered to IR, so the
   decompressor at `$001D44` aborted with an illegal-instruction exception.
5. **Code in work RAM.** The game writes a `JMP $0005B4` trampoline to `$FF0004`
   and executes it. The JIT could only compile from ROM. It now decodes code from
   the 64 KB work-RAM window (using a memory base so absolute targets stay
   correct) and retranslates a RAM block when its bytes change.

`kRecompilerCacheVersion` was bumped for each semantic change.

## Hardware defects found and fixed

1. **VDP DMA source address.** The DMA source registers hold `A1-A23` (a word
   address); the byte address is the register value shifted left by one. The
   emulator used the register value directly, so palette uploads read from the
   wrong RAM offset and CRAM stayed black. Palette DMAs are now correct and a full
   64-entry palette is loaded.
2. **VSRAM size.** The VDP has 64 vertical-scroll words; the model only had 40, so
   entries 40-63 read as zero.
3. **Horizontal scroll mode.** Register `$0B` bits 1-0 select full-screen
   (`00`), eight-line (`01`), per-8-line cell-row (`10`) or per-scanline (`11`)
   scrolling. The renderer decoded mode `10` as a per-tile-column table, which
   shifted individual name-table columns and produced sheared logos and dropped
   glyphs. It now indexes the scroll table by line (or by 8-line band) for the
   documented modes, and per-column VSRAM is applied when register `$0B` bit 2
   selects column vertical scrolling.
4. **DMA fill pattern.** Fill DMA replicates the last data-port byte into both
   halves of every word.
5. **Sprite attribute layout.** The sprite entry stores the tile index, palette,
   priority and H/V flip flags in the `+4` word; the `+6` word only holds the X
   coordinate. The renderer read the palette, priority and flips from `+6`, so
   multi-palette sprites (the title-screen kanji) rendered black and flipped
   sprites used the wrong tile. The flag word is now parsed correctly and sprite
   tiles are addressed column-major (vertical first).
6. **VDP priority ladder.** The compositor treated low-priority sprites as being
   in front of high-priority planes. The hardware order is backdrop, plane B low,
   plane A low, sprite low, plane B high, plane A high, sprite high; the renderer
   now encodes exactly that order.
7. **HV counter.** `readHV()` returned a constant horizontal value, so code that
   polls an H-counter bit to synchronise with the raster (the `OPTIONS` screen
   entry) spun forever. The H counter is now derived from the 68000 cycle position
   inside the scanline and the V counter follows the documented `EAh→E5h` wrap.
8. **VSRAM plane interleaving.** VSRAM words are interleaved per plane (`word 0 =
   plane A, word 1 = plane B`, or `column * 2 + plane` in 2-cell mode). The
   renderer used word 0 for both planes, so the plane B midground was scrolled
   off-screen and the forest trunks were missing. Both planes now read their own
   scroll words.
9. **YM2612 register map.** Frequency/algorithm/pan registers are banked per
   channel, and per-operator registers are stored in `S1, S3, S2, S4` order. The
   synth read them from bank 0 and in operator order, so channels were detuned,
   muted or modulated by the wrong operator. The register file is now banked and
   the operator offsets match the hardware.
10. **Z80 bank window.** The Z80 `$8000-$FFFF` window is controlled by the 9-bit
    shift register at `$A06000`/`$6000` and maps a 32 KB page of the 68k address
    space (`base + offset`, `base & 0xFF8000`). The emulator used an unrelated
    register at `$A13000` and shifted by 19, so sound-effect/sample data read
    through the window was wrong. The shift register and both programming paths
    are implemented, and the 68k Z80-RAM write mirror `$A02000-$A03FFF` is now
    writable.
11. **Sprite colours `3Eh`/`3Fh` without shadow/highlight.** Palette 3 entries 14
    and 15 are shadow/highlight operator pixels *only* while register `$0C` bit 3
    (S/TE) enables the mode; with S/TE clear they are ordinary palette colours.
    The renderer always lowered them to intensity operators, so any sprite drawn
    with those entries became invisible (on a dark background the "operator" is
    indistinguishable from black). This erased, for example, the stage-end **GO**
    marker and the red impact effect after a hit. The operator path is now gated
    on the S/TE bit and the colours are drawn normally when the mode is off.
12. **VDP status register constant bits.** The status port never asserted d13,
    d12 and d10 (which hardwired read as 1) and never set the FIFO-empty flag
    (d9). Code that polls `$C00004` for the FIFO/VDP-ready state before writing
    during an effect would spin forever with the display already blanked, which
    looks exactly like a crash (black screen, emulator still running). The
    status word now returns `0x3600 | flags`, with the DMA-busy bit modelled and
    the FIFO reported empty (the FIFO itself is not simulated).
13. **JIT `MOVEM.L (An)+` with An inside the register mask.** A matched
    `MOVEM.L #$FFFF,-(A7)` / `MOVEM.L (A7)+,#$FFFF` pair is how the game unwinds
    a full-register frame. Hardware leaves the *incremented address* in An and
    ignores the value read from memory. The IR interpreter did this correctly,
    but the x64 generator reloaded An from the state after the loads (which had
    just overwritten it with the value read from memory) and then added the
    increment on top of that. In Shinobi III's Round 1 boss code the popped value
    was `$FFFFFFF0`, so A7 became `$FFFFFFF0 + $40 = $00000030`; the following
    `RTS` read `$00000320` and jumped to the boot routine, wiping the screen.
    The generator now computes the final address before the loads. A differential
    JIT-vs-interpreter test plus an interpreter semantic test cover it, and
    `kRecompilerCacheVersion` was bumped.
14. **YM2612 key-on channel field and envelope rates.** Register `$28` selects the
    channel with a non-linear field (0,1,2 = channels 1-3, 4,5,6 = channels 4-6).
    The synth decoded it linearly, so channel 4 was never keyed on and channel 5's
    part was routed into channel 6, which the driver leaves in DAC mode and is
    therefore silent. A whole layer of the music was missing. Envelope phases also
    advanced 1-2 attenuation steps per sample regardless of their rate register,
    which turned percussive patches into 3 ms clicks. The channel field now
    decodes per the manual (code 3/7 key nothing, operator bits select S1..S4).
    Both are covered by tests and documented in `AUDIO.md`.
15. **YM2612 envelope generator, algorithms, feedback and timers.** The envelope
    model was a period approximation without key scaling or the hardware's rate
    tables; the shared 12-bit counter now advances at `clock/144/3` from the
    Genesis Plus GX tables (verified against the YM2612), so a slow decay keeps
    its body for seconds instead of collapsing to the sustain level. Algorithm 4
    was wired as a 3-carrier network and algorithm 6 let operator 1 modulate
    operator 3; both now follow `setup_connection` (ALG4 = O2+O4 carriers,
    ALG6 = O1→O2 only, carriers O2/O3/O4). Operator-1 feedback was 64 times too
    weak (now `(prev0+prev1) >> (10-FB)` sine steps). Timer A/B were counted at
    the output sample rate instead of `clock/144` and now use the hardware reload
    and status-flag semantics. The sine table was 256 nearest-neighbour entries;
    it is now the chip's 1024-entry half-step table with interpolation. All are
    covered by tests and documented in `AUDIO.md`.
16. **Read-modify-write with postincrement/predecrement operands.** Both the
    IR interpreter and the x64 generator captured the effective address
    twice for RMW instructions: the read applied the `(An)+` increment (or
    the `-(An)` decrement) and the write recomputed the address from the
    already-updated base register and applied the update a second time.
    `ADDQ.W #2,(A0)+` therefore modified the *next* palette slot and skipped
    a register slot per step. Shinobi III does not use RMW forms with
    postincrement/predecrement operands, so it was unaffected; Sonic the
    Hedgehog's palette fade-in at `$001E1E` increments every CRAM entry with
    `ADDQ.W #2,(A0)+` (plus `ADDI.W #$0200`/`#$0020` channel steps selected
    by unsigned `CMP`/`BHI`), so its CRAM never converged to the target
    palette: sprites loaded directly into CRAM looked right while every
    plane and the title scene rendered with rotated colours (magenta sky,
    cyan palm leaves, no greens/browns in CRAM at all). The interpreter now
    captures the RMW address once (`RmwDest`), the generator defers the
    postincrement in `loadRmw`/`storeRmw`, and `kRecompilerCacheVersion` was
    bumped to 13. Covered by `interp_palette_fade_step_converges` (the exact
    fade subroutine from the ROM), `interp_cmp_bhi_unsigned` and the
    JIT/interpreter differential `jit_rmw_postincrement_predecrement`.
17. **DMA fill byte timing (Sonic title-screen dashes).** Sonic's
    `ClearVRAM` (`$0012C4`) triggers a fill DMA and writes the fill byte
    (`0`) to the data port *afterwards*: on hardware the byte is taken from
    the data register during the transfer, so the following write wins.
    The emulator executed the DMA atomically at the control write with the
    previous byte (`0x08` left over from the SEGA screen upload), filling
    VRAM with `$0808` instead of `$0000`. Plane A nametable cells no chunk
    overwrote therefore read `$0808` (tile 8, h-flipped) instead of `$0000`
    (tile 0), and tile 8's last rows (a dash of pixel 14 in the decompressed
    title art, verified byte-for-byte against an independent Python
    translation of the Nemesis decompressor) repeated across the whole
    title background. Fill DMA is now deferred to the next VDP access
    (`flushPendingFill`), so a data write issued right after the trigger
    supplies the byte, as on hardware. Covered by
    `vdp_dma_fill_byte_written_after_trigger`.
18. **Z80 frame budget never accumulated.** `Machine::runFrame` computed the
    per-line Z80 cycle target within a single frame (0..59736) but compared
    it against the cumulative `Z80::cycles()`, so after the first frame in
    which the Z80 ran, the remaining budget was always zero and the Z80
    never executed again (frozen at ~8522 instructions in both games).
    Shinobi III was unaffected audibly because its 68k driver writes the
    YM2612 directly; Sonic's Z80 driver, which must process the mailbox and
    stream DAC samples, never ran. The target is now cumulative
    (`frameBase + per-line slice`).
19. **Z80 `INC`/`DEC` register-pair byte order.** `INC BC/DE/HL` incremented
    the high byte and carried into the low byte (and `DEC` mirrored it);
    the low byte must be incremented with carry into the high byte. Sonic's
    DAC streaming loop stepped its sample pointer by `$100` per byte and
    played every 256th sample byte as noise. Covered by
    `z80_inc_dec_register_pairs`.
20. **YM2612 DAC gating.** The DAC path required CH6 key-on and pan bits;
    Sonic's driver streams the SEGA voice sample with only the `$2B` DAC
    enable bit set (no key-on, `$B6` pan stays 0) and it is audible on
    hardware. The DAC now follows the enable bit alone, centred when no pan
    bit is set. Covered by `ym2612_dac_plays_without_keyon_or_pan`. With
    defects 18-20 fixed, the SEGA screen voice plays (27,000 DAC writes =
    the ROM sample at `$79688`, captured WAV shows the voiced burst at
    ~2.7-4.3 s) and Green Hill music/DAC drums play; Shinobi III's FM levels
    are unchanged and its DAC drums now play as on hardware.
21. **VDP HBlank status bit never asserted.** `readControl` never set bit 2,
    so guest code polling the status port for HBlank with interrupts masked
    spun forever. Sonic 2's VRAM upload routine (`$000F62`) waits for that
    bit during level loads: the idle attract demo hung on a black screen.
    The bit is now derived from the 68000 cycle position inside the line
    (same dot model as `readHV`): asserted once the dot counter passes the
    active pixels. With this, Sonic 2's attract demo loads instead of
    hanging on a black screen (its split-screen layout renders garbled —
    see below).
22. **Z80 DD/FD `LD H/L,(IX+d)` wrote IXH/IXL.** In the DD/FD dispatch, the
    generic `LD r,r'` path redirected H/L accesses to IXH/IXL whenever a
    prefix was active, including when the other operand was `(IX+d)` memory
    — where H/L must be the real registers. Every sequencer note fetch in
    Sonic 2's Z80 driver (`LD L,(IX+3)` / `LD H,(IX+4)`) corrupted IX,
    eventually stepping it into the code area and patching the driver's
    `CALL NZ` into a `JP` into data (Z80 frozen in HALT with interrupts
    disabled). Also added the missing DD/FD `INC/DEC` IXH/IXL and `LD r,n`
    forms, which were silently dropped. Covered by
    `z80_dd_ld_hl_indexed_keeps_ix`.
23. **Z80 DD/FD CB displacement fetched after the CB opcode.** The encoding
    is `DD CB <displacement> <cb-op>`, but the dispatch fetched the CB opcode
    first, interpreting the displacement byte as the operation and using a
    stale displacement for the address. Sonic 2's sequencer tests channel
    flags with `BIT/RES/SET (IX+0)` dozens of times; each one ran as a rotate
    on a wrong address and desynchronised the instruction stream, so the
    driver keyed channels with garbage patches (pan 0, silent FM) while the
    DAC-only SEGA voice still played. Covered by
    `z80_dd_cb_bit_set_res_indexed`.
24. **Z80 `LD (nn),HL` byte order.** The HL pair stored/loaded big-endian
    (its round-trip was self-consistent, but pointer tables built
    little-endian — ROM data, ED forms, manual byte accesses — read back
    swapped), and the DD store used big-endian against its little-endian
    load. All forms are now little-endian like the hardware. Covered by
    `z80_ld_indirect_hl_ix_little_endian`. With defects 22–24 fixed, Sonic
    2's title music and level music play (all FM channels sounding with
    correct pan in the audio probe; previously only the DAC SEGA voice was
    audible). Sonic 1 and Shinobi III regressions re-checked by SHA-256.
25. **VDP auto-increment treated as unsigned.** Register 15 was believed
    to be a signed increment ($80-$FF step backwards) so transfers with a
    negative stride would write backwards. Found while investigating the
    Sonic 2 attract split (364 VRAM bytes in the object tile area were
    wrong); the attract split itself was a different defect (see defect
    26 below). **This diagnosis was wrong — superseded by defect 27.**
    Covered (incorrectly) by `vdp_negative_autoincrement` at the time.
26. **Interlace double-resolution mode not implemented (Sonic 2 attract
    demo / two-player split screen).** Sonic 2's split mode sets register
    $0C to $87 (LSM bits 2-1 = 11): the VDP runs at double vertical
    resolution (320x448) with 8x16 tiles, one field per frame, HInt
    ($0A = 107) switching plane A to the $A000 copy and the VScroll pair
    at field line 108, and a 320-word SAT DMA. The renderer ignored the
    interlace bits, so it rendered both viewports as progressive 8x8-tile
    224-line screens: the bottom viewport showed the solid underground
    tile rows repeated, and the background was scrambled. The chunk
    loader, VRAM and CPU were always correct — verified by comparing
    VRAM/RAM dumps cell by cell against a Kega Fusion 3.64 savestate at
    matched camera positions (planes A1/A2/B 98.7%/99.2%/100% identical);
    the earlier hypothesis that the loader wrote wrong destinations was
    wrong (it came from offline renders reusing the same renderer bug).
    Register $10 VSZ/HSZ are also shared by both planes on the 315-5313
    (there are no per-plane size fields), which the renderer now states
    explicitly. The renderer now handles double-res interlace as a
    single field (logical line = 2 x output line, 8x16 tiles, sprite Y
    offset +256 logical pixels with a 10-bit Y field), matching Fusion's
    squished split-screen presentation. Covered by
    `vdp_interlace_double_res_tiles_and_sprite_y`.
27. **VDP auto-increment is unsigned (defect 25 reversed).** Register 15
    adds its byte value unsigned: $80 means +128 (one 64-cell nametable
    row), which Sonic 2's loader uses to fill empty cells down a column
    from a plane base ($C000 queue entries, auto-increment $80, fill
    value $85D8). Defect 25's signed interpretation stepped backwards
    ($C000-$80...) out of the nametable and overwrote tile graphics
    below the plane — visible as striped segments cutting through the
    Chemical Plant level-card lettering in the attract demo (letter
    sprite tiles at $B000-$BFFF overwritten every 128 bytes), while the
    1P title/level screens were unaffected because their loaders don't
    use the $80 fill stride over text tiles. Verified against Kega
    Fusion savestates taken during the CPZ card (Fusion plane A column
    0 filled downwards with $85D8 from $C000, letter tiles intact) and
    by the card rendering cleanly afterwards. All data/DMA paths now
    add register 15 unsigned. Covered by
    `vdp_autoincrement_is_unsigned`.
28. **PSG latch type bit inverted, unipolar PSG output, held DAC DC.**
    Three audio defects produced a constant buzz/whine under otherwise
    correct music: (a) the SN76489 latch type bit (bit 4 = register
    address LSB: clear = frequency, set = volume) was decoded inverted,
    so the SMPS driver's volume-15 silence writes (`9F/BF/DF/FF`) became
    period-15 writes and its tone-3 frequency writes (`C0` + data)
    became volume 0 — a constant 7457 Hz square (period 15 at
    3579545/(32*15)) at maximum PSG volume under Sonic 2's title/demo
    music (FFT peak ~750 vs ~5 in a Kega Fusion WAV log of the same
    music); (b) PSG tone/noise outputs were unipolar (0..amp), adding a
    DC offset whenever a channel was active; (c) the YM2612 DAC held its
    last sample forever when the driver stopped streaming, sitting at a
    constant DC offset (measured +0.047 FS on Sonic 2, vs ~0.001 after
    the fix). Fixes: correct latch decoding (with a regression test using
    the driver's own silence-write sequence), bipolar PSG output, and a
    ~10 Hz one-pole AC-coupling high-pass on the DAC output so a held
    sample decays to silence. Covered by
    `psg_volume15_latch_is_silent_not_period`.
29. **YM2612 timer IRQ must not be delivered to the Z80 (Sonic 3
    accelerated music + freeze in demo 2).** On Genesis hardware the
    YM2612 /IRQ pin is not connected to the Z80 (Sega Retro YM2612
    notes); its timers are polling-only (status flags, cleared via
    register $27 reset bits). The machine nevertheless delivered them
    as Z80 interrupts. Sonic 3's driver enables both timers
    ($27 = $0F) around demo load/unload phases and polls the flags for
    DAC/sequencer pacing; with spurious INT delivery the handler
    re-entered hundreds of times per second (measured ~850 entries/s
    from t=50s), double-ticking the sequencer (accelerated music
    after the first demo) and corrupting driver state (10 s of
    digital silence instead of inter-demo title music). Clearing the
    flags at delivery (acknowledge) fixed the tempo but broke the
    driver's flag polling — the 68k then waited forever on a Z80
    mailbox reply and the picture froze in demo 2 (Marble Garden
    underwater, ~frame 5501) while audio continued. Fixed properly
    by not delivering YM timer interrupts to the Z80 at all (VBlank
    INT from the interrupt controller is unaffected). Verified by
    long WAV captures (title → demo 1 → title → demo 2) whose
    per-10s onset medians and beat peaks track the Fusion capture
    block by block, the inter-demo title music playing again, demo 2
    progressing past the former freeze point, and Sonic 1/2 +
    Shinobi III captures unchanged.
30. **24-bit PC masking in code-image selection (Sonic 3 demo 2
    freeze).** The 68000 PC is 32 bits wide but the bus is 24 bits.
    Sonic 3's VBlank trampoline in RAM is entered with the full
    vector-table long $FFFFF608 in PC (via register jumps in the
    demo-2 load path); the interpreter and JIT image selection
    compared the unmasked PC against ROM/RAM ranges
    (`pc <= 0xFFFFFF`), missed the RAM window, failed to build the
    block ("block runs past end of code image") and raised an
    illegal-instruction exception into the crash vector at $200 —
    frozen picture in Marble Garden's underwater section (demo 2,
    ~frame 5406, TIME 0:15) while audio continued. Both selectors now
    mask PC to 24 bits for the ROM/RAM decision (builder offsets
    unchanged). `kRecompilerCacheVersion` bumped to 14.
31. **ROM mirroring extended into the lock-on window (Sonic & Knuckles
    "NO WAY!" screen).** Cartridges under 2 MB mirror across the 4 MB
    ROM window, but at 2 MB and above $200000+ is the lock-on slot
    window (lower cartridge), not a mirror of the upper ROM. The bus
    mirrored a 2 MB ROM there, so Sonic & Knuckles' boot lock-on
    checks (comparing the long at $200100 against "SEGA" and the
    serial at $200180 against Sonic 2's) read its own header and took
    the locked-on path, ending at the "NO WAY!" screen instead of
    standalone boot. Reads at/above ROM size now return open bus
    ($FF) for ROMs of 2 MB and up; smaller ROMs keep mirroring.
    Combined 4 MB lock-on dumps (Sonic 3 & Knuckles as one image) read
    the lower header directly from the image and are unaffected.
    Verified: S&K standalone now reaches the title screen; Sonic 1
    (512 KB, mirrored) frame-identical, Sonic 2/3 and Shinobi III
    boots unchanged.
32. **MOVEM.W loads did not sign-extend into data registers (Golden Axe
    player select).** On the original 68000, a word-size MOVEM restore
    sign-extends into Dn as well as An (the 68010+ preserves the high
    word in Dn). We preserved it, so Golden Axe's select-screen setup
    — which saves a $FFFFC1A0 pointer in D5 with `MOVEM.W`, zeroes D5
    with `MOVEQ`, and restores expecting the extension — produced
    $0000C1A0 (ROM) instead of $FFFFC1A0 (RAM) for the Tyris and
    Gilius objects. Their behaviour read the wrong struct from ROM,
    set the sprite-hide bit at object+2, and the sprite builder
    skipped them, leaving only Axe Battler on the SELECT PLAYER
    screen. Verified against Kega Fusion 3.64 captures and
    VRAM/RAM dumps: all three character objects now restore
    $FFFFC1A0 and the sprite table grows from 7 to 25 sprites.
    Interpreter and JIT fixed; `kRecompilerCacheVersion` bumped
    to 15. Regression tests:
    `interp_movem_word_load_sign_extends_data_registers` and
    `jit_movem_word_load_sign_extends_data_registers`.
33. **DMA fill took the stale data-latch byte for even-address byte
    writes (Golden Axe grey stage).** After a fill-DMA trigger, the
    fill byte is the byte next written to the data port. Golden Axe's
    plane clear writes it with a byte store (`MOVE.B D5,$C00000` with
    D5 = 0); for an even-address byte write that byte sits in the high
    half of the merged word, but the fill used the merged word's low
    byte — whatever the latch last held ($EE left over from cleared
    tile data). Plane A was filled with $EEEE entries (an opaque grey
    tile on the priority layer) covering the whole stage after the
    story intro, leaving only the window-plane HUD visible. Word
    writes were unaffected (Sonic's ClearVRAM path). Fixed by taking
    the fill byte from the byte actually written in `writeDataByte`.
    Regression test:
    `vdp_dma_fill_byte_written_as_byte_after_trigger`. Verified:
    Golden Axe now proceeds from the story intro into Stage 1
    gameplay unaided (walk-in, enemies, combat, camera scroll),
    matching Kega Fusion 3.64 captures; Shinobi III story screen and
    Sonic 1 title boots unchanged.
34. **Controller control registers reset to 0x40, breaking Golden Axe's
    pad setup (A/B buttons dead, B/C could pause).** Golden Axe's boot
    code reads bit 6 of the port-3 control register ($A1000D) for TMSS
    detection; with it set, boot jumps past the block that clears RAM
    and installs the pad-remap table pointer at $FE38 ($017194). The
    pad routine then ORs button bits from table bytes read through a
    null pointer (ROM vector area: 00 FF 00), so the attack (A) and
    jump (B) bits never reached the assembled pad byte, while B/C
    presses could leak a spurious Start bit and pause the game.
    Kega Fusion reads that control bit as 0 at reset, taking the
    full-init path. Fixed by resetting the control registers to 0x00
    (`Controllers::reset`); the TH data protocol itself was already
    correct. Verified headless: A/B/C now trigger attack/jump/magic
    action states with no pause, and Sonic 1 (Start to gameplay),
    Shinobi III and the Sonic 2 attract demo boot unchanged.
    Regression coverage in `controllers_idle_is_active_low_released`
    (reset values) — the boot-path interaction itself is covered by
    the Golden Axe headless runs above.
35. **Register writes did not clear the VDP code register (Golden Axe II
    garbage everywhere).** On hardware, writing a VDP register clears the
    code register, and any data-port access clears the control-port
    write-pending flag. We kept the previous code across register writes,
    so Golden Axe II's loader — which streams data-port writes after
    per-frame register writes during the SEGA-logo/story load — had those
    writes honoured instead of ignored. They landed at odd VRAM addresses
    (byte-swapped, as hardware does for odd addresses) and filled tile 0
    with stream garbage; every empty plane-A cell (tile 0) then drew that
    garbage over plane B, producing blue noise at the SEGA logo and a
    tiled mosaic over the story screen, while plane B alone and the
    sprites rendered perfectly. Fixed by clearing `code_` on register
    writes and the pending flag on data-port/control-port reads. The
    hardware documentation (Charles MacDonald, verified on real hardware)
    names Golden Axe II as relying on exactly this behaviour. Regression
    test: `vdp_register_write_clears_code_register`. Verified headless
    against Kega Fusion 3.64 captures and VRAM dumps: tile 0 is now all
    zero, the SEGA logo, all four story pages, the title screen, the
    attract demo and Stage 1 gameplay (Start → menu → character select →
    stage) render correctly; Shinobi III, Sonic 1/2/3, Sonic & Knuckles
    and Golden Axe boots are unchanged.
36. **Golden Axe I stage-load backdrop tint (DMA timing).** Between
    character select and Stage 1 the loader streams tile chunks through
    the VDP data port with the display disabled and interrupts unmasked.
    Tracing showed the exact failure: our VBlank handler's CRAM DMA
    landed in the middle of a streaming chunk, overwriting the VDP
    address/code registers the chunk relied on, so the remaining tile
    words were routed to CRAM (wrapping) instead of VRAM. The last of
    them left CRAM entry 0 (the backdrop colour, register 7 = 0) holding
    a tile-derived brown (`$000A`, RGB 72,36,0) for ~45 frames until the
    next palette DMA — the brown load screen. Kega Fusion 3.64 shows
    black throughout (verified with captures and a savestate at the same
    loader phase: identical registers, CRAM still zero), because its DMA
    timing keeps the chunk inside the frame. The phase drift came from
    DMA timing: 68k-to-VDP DMA was free (on hardware the 68000 is halted
    for the transfer, one bus read plus the VDP write per word), and the
    fill busy window modelled the rate by guess. Test ROMs under Kega
    Fusion 3.64 measured its model precisely: a 1024-word 68k DMA
    advances an HInt line counter by only 1-2 lines (effectively no CPU
    halt charged), and a fill-busy poll loop counts zero iterations
    (fill applied instantly, busy never asserted). Fusion's zeroes are
    its own simplification, though: Golden Axe III's title handler
    (DMA bursts plus a `DBF` delay loop gating the display-enable
    write) shows the opposite sensitivity — charging 16 cycles/word
    pushed its display-on write to line 34 and clipped the logo's top
    rows, while ~4 cycles/word leaves it intact. The emulator now
    charges 4 cycles/word of halt for 68k DMA in `executeDma` (types
    0/1; the interpreter's `totalCycles` accounting includes them) and
    keeps the fill/copy busy windows at the hardware rates (~12
    cycles/word for fill = one word per 8 VDP cycles; copy 16). Covered
    by `vdp_68k_dma_halts_cpu_cycles` and `vdp_fill_dma_busy_window`.
    Verified headless: Golden Axe I proceeds from character select into
    Stage 1 with a black load screen under several input timings;
    Golden Axe III's title logo renders complete; Golden Axe II,
    Shinobi III, Sonic 1/2/3 and Sonic & Knuckles boots/attract are
    unchanged. The earlier busy-window model for fill/copy and the
    `totalCycles` maintenance landed with the previous investigation
    of this defect.
37. **3 Ninjas Kick Back black screen after player select (HInt and Z80
    bus status).** Three small hardware-model deviations combined into a
    deadlock. (a) Reading `$A11100` returned a constant 0: bit 8 must read
    1 while the Z80 owns the bus (released) and 0 once granted, and the
    game's HInterrupt handler (`$1F22`) only runs its sound update when
    the released-state bit reads 1. (b) HInterrupts were gated on the
    display being enabled, but the H-counter keeps running while blanked
    — the game blanks the display during the stage load yet still needs
    the HInt-driven sound update to complete sound commands. (c) Writing
    the HInt reload register (10) reset the running counter immediately;
    on hardware the new period applies at the next expiry, and the
    handler writes reg10=$FF on entry while expecting the already
    reloaded period to elapse once more, running the update on the
    second HInt of the frame (the handler skips odd-numbered HInts via
    its `$F1B0` counter). With all three, the driver update never ran
    after the main loop issued sound command 3 (`$F1F8`): the main
    thread spun at `$000ACC` on `CMPI.B #$FF,$FBF2` forever, the display
    stayed blanked and CRAM stayed zero (black screen). A Fusion
    gameplay savestate confirmed the expected steady state
    (`$A006=$228E`, `$FFFD3C` cell pointer `$00A00864`). Fixed in
    `Bus::readIo` (status bit follows the grant, matching the existing
    immediate-grant execution model; the delayed-grant variant starved
    the Z80 in the driver's acquire/release wait loop `$1D8C0E`),
    `Vdp::beginLine` (H-counter runs blanked) and `Vdp::writeRegister`
    (reg10 writes no longer reset the counter). Regression tests:
    `bus_z80_bus_status_bit`,
    `vdp_hint_runs_blanked_and_reg10_reload_is_deferred`. Verified
    headless with a scripted run (title → player select → story →
    gameplay, including walking/jumping input): the first level renders
    and plays, CRAM is populated, and Golden Axe I's scripted session is
    frame-identical to the pre-fix baseline. Two follow-up presentation
    defects in the same game were fixed with it: the window plane
    replaced plane A outright, punching backdrop-coloured holes through
    the HUD where the window nametable is transparent (a transparent
    window pixel must show plane A through); and the HInt counter was
    reset at every frame boundary and frozen during VBlank, which
    phase-locked the display-enable HInterrupt to line 13 and clipped
    the top HUD rows — the counter now free-runs through VBlank,
    re-anchors there from the reload value the VBlank handler just
    wrote, and pending VDP interrupts latch until the 68000 accepts
    them instead of being dropped while SR masks them
    (`vdp_window_transparent_pixel_shows_plane_a`). The game runs in
    H32 (256px) mode during gameplay; the presentation now crops the
    32px backdrop borders the 320px framebuffer carries for that mode
    instead of stretching them into blue bars around the picture.
38. **3 Ninjas Kick Back HUD icons/timer missing (window nametable
    stride, RIGHT/DOWN boundaries, HInt inactive reload).** The
    gameplay HUD (character portrait and lives, globe/counter icons,
    the centre timer digits and the item boxes) rendered clipped to
    slivers over a scrambled strip below the score row, while Kega
    Fusion 3.64 showed the full HUD. The VRAM itself was correct:
    comparing our VRAM dump against a Fusion savestate at the same
    gameplay state showed the window nametable identical except for
    the dynamic digit cells. Three renderer defects caused it.
    (a) The window nametable is fetched with a fixed 32-cell row
    stride in H32 mode and 64 in H40 (MacDonald; BlastEM), but the
    renderer always used 64, so in this H32 game every window row
    below the first read the wrong row and rows 3-4 landed on the
    tile-pattern data stored after the table at `$D140`. (b) The
    register 17/18 direction bits were measured back from the far
    edge (`width - winH`, `displayHeight - winV`); on hardware
    RIGHT=1 shows `[WHP*16, width)` and DOWN=1 shows
    `[WVP*8, bottom)`, a zero field with the direction bit set
    selects the whole axis, and either axis test alone puts the
    pixel in the window. The window also now takes its own tiers in
    the priority ladder (above low sprites / above high sprites)
    instead of plane A's. (c) The HInt counter decremented through
    VBlank and was re-anchored once at line 225; on hardware it is
    loaded from register 10 at line zero, at every expiry and on
    every inactive line. This game's VBlank handler arms
    reg10=$0D and its HInt handler stores $FF on entry, so the
    free-running counter drifted the display-restore HInterrupt by
    the frame-length remainder every frame, showing stage scenery
    above the HUD on some frames instead of Fusion's backdrop band
    (lines 0-12 blank, first displayed line 13/14, HUD rows 15-38).
    Fixed in `Vdp::renderLine` (width-dependent window stride and
    base mask, boundary formulas, window priority tiers) and
    `Vdp::beginLine` (counter held at the reload value on inactive
    lines). Regression tests:
    `vdp_window_h32_nametable_stride_is_32_cells`,
    `vdp_window_right_down_and_zero_field_boundaries`,
    `vdp_window_high_priority_above_high_sprite`,
    `vdp_hint_counter_held_through_inactive_lines`. Verified
    headlessly against the Fusion savestate and captures: idle
    gameplay and a walked run (portrait/lives, globes, counters,
    timer counting down, death -> CONTINUE -> game over -> title)
    render the full HUD, and Shinobi III (attract HUD), Sonic 1
    (Green Hill HUD), Sonic 2 (attract HUD) and Golden Axe I
    (attract Stage HUD) boots are unchanged.
39. **Battery-backed SRAM was decoded as ROM (Phantasy Star II/III/IV).**
    Phantasy Star II showed spurious "Let me check the backup / Game N
    cannot be played" dialogs, a bogus "no room to save" prompt and
    garbage glyphs in the CONTINUE slot list (its SRAM write/read loops
    at `$00D630`/`$00D68A` ran thousands of times while every write was
    dropped); Phantasy Star IV's slot handling and Phantasy Star III's
    `"PHANTASY STAR3"` signature check at `$200001` could never succeed
    either. The bus treated the whole `$200001-$203FFF` window as
    mirrored ROM. The header block at `$1B0` (`"RA"`, access-type byte,
    big-endian start/end longs at `$1B4`/`$1B8`) is now parsed in
    `validateRom`, and the bus implements the three access modes the
    type byte selects ($A0/$E0 word, $B0/$F0 byte-even, $B8/$F8
    byte-odd) with the hardware lane semantics: in byte-odd mode only
    odd addresses hit SRAM (the even lane still reads the ROM), mirrored
    in byte-even mode, and word accesses compose from the lanes.
    Contents are zero-filled at power-on, survive soft resets, and
    persist to `saves/<game>.srm` next to the game executable/ROM base
    (atomic writes; loaded at start, periodically while dirty and on
    reset/exit; legacy `<rom stem>.srm` is still read; `retrotool`
    honours `MD_SRAM=`).
    Regression tests: `sram_header_parsed_from_rom`,
    `sram_byte_odd_lanes_and_word_composition`,
    `sram_word_and_byte_even_modes`, `sram_absent_rom_ignores_writes`,
    `sram_file_persistence_roundtrip`. Verified headlessly: Phantasy
    Star II's backup dialogs are gone, the NEW GAME/CONTINUE/ERASE menu
    and CONTINUE slot list are clean and the intro reaches the first
    town; Phantasy Star IV's single-START prompt and Phantasy Star III's
    save-check flow behave as in Kega Fusion 3.64 with an absent/erased
    SRAM file (Fusion captures compared for all three).
40. **JIT retranslated a self-modifying RAM block forever (Contra Hard
    Corps).** The title-logo HInterrupt handler installed in work RAM
    at `$FFFFE000` increments its own operand word at `$FFE022` once
    per scanline (`ADDQ.W #2,$FFE022.L`), so the block starting at
    `$FFFFE00E` failed its guest-bytes check on almost every visit.
    Each visit compiled a fresh native block and abandoned the old one
    in the bump allocator: 58,059 distinct blocks (16.6 MB of x64 code)
    by frame 1800 and 610,254 blocks (174 MB) by frame 30000, still
    growing. Stale RAM translations are now retained per PC as
    variants matched by exact guest bytes, so a recurring content
    reuses its native code (variants are always served natively:
    interpreting just this block changes its HV-counter cycle
    accounting relative to neighbouring native blocks).
    Regression test: `jit_ram_self_modifying_variants_are_reused`.
    Verified: Contra Hard Corps now stabilises at 3,309 compiled
    blocks from frame 5000 to frame 30000, and Stage 1 matches the
    Kega Fusion 3.64 captures (title menu, character select, briefing
    pages advanced by B, HUD). The full test suite stays green.
41. **VDP byte lanes for odd port addresses returned zero (Mortal
    Kombat / Mortal Kombat II would not boot).** Both games hung on a
    black screen from power-on (empty VRAM, CPU parked in a VBlank-wait
    subroutine): they poll the status register's low byte with a byte
    test at `$C00005` (`BTST.B #3,1(A6)`), but `Bus::read8` dispatched
    the VDP ports on even addresses only (`$C00004`/`$C00006` control,
    `$C00000`/`$C00002` data), so odd lanes fell through to `return 0`
    and the waited-for bit never asserted. Word reads returned the
    correct status word, and JIT/interpreter agreed (both hung
    identically), which isolated it to the bus. Byte accesses now
    dispatch on the three 4-byte port groups (data `$C00000-$C00003`,
    control `$C00004-$C00007`, H/V counter `$C00008-$C0000B`) with the
    even address as the high lane and the odd address as the low lane;
    byte writes to the control port present the addressed lane of the
    control word. Regression test: `bus_vdp_byte_lanes`. Verified:
    Mortal Kombat boots through the logos, story, title and menu into
    the first fight (Kano vs Sonya, "FINISH HIM" reached) and Mortal
    Kombat II boots through its Acclaim logo and title fade into the
    fighter select, ladder and first fight, matching Kega Fusion 3.64
    captures. Mortal Kombat 3, which polls with word reads, was
    unaffected and re-verified after the fix.
42. **Cartridge bankswitching for >4 MiB ROMs was not modelled (Super
    Street Fighter II).** The 5 MiB image describes a 4 MiB window in
    its header (`romEnd=$3FFFFF`); the top 1 MiB is bank-switched into
    it in 512 KB windows selected by byte writes to `$A130F3-$A130FF`
    (window 0 fixed). Our bus dropped those writes and mapped the
    window identity, so the entry stub's bank checksum failed (it
    summed bank 6 where bank 8 was expected) and the game parked on
    its red fail screen forever. `Bus` now keeps per-window bank
    registers (identity at reset, window 0 fixed) for images larger
    than 4 MiB only, translation happens in `romByte()` (covering CPU
    reads and VDP DMA), and the JIT decodes code from the 4 MiB window
    for such images. Regression test: `bus_rom_bankswitching`.
    Verified: the game now passes its self-check and boots through
    the SEGA/Capcom logos to the title logo (frame ~2400, matching
    Fusion); see the Super Street Fighter II bullet below for the
    remaining attract-demo derail.
43. **The 6-button pad's third phase (X/Y/Z/Mode) was never
    serialised.** `Controllers::readData` only produced the two
    3-button phases, so X/Y/Z/Mode bits set by bindings (and by the
    sixButton setting) never reached the game — Street Fighter II
    Turbo's punches and the Street Fighter II' CE/Super pad layouts
    depend on them. The TH=1 read at counter==2 now returns
    Z/Y/X/Mode (active-low) on bits 5-2 with bits 1-0 low, the
    6-button detection signature; with sixButton disabled the pad
    repeats phase 1 as a 3-button pad does. `retrotool` honours
    `MD_SIX_BUTTON=1` for headless 6-button testing (the launcher
    already enables it from settings). Regression test:
    `controllers_six_button_third_phase`.
44. **Per-exception/per-failure logging could flood the log file and
    stall emulation.** `Log::write` opened and closed the log file for
    every line, and the JIT logged a five-line dump for every failed
    block compilation with no limit. A guest parked executing data
    (Super Street Fighter II's attract derail, below) faulted tens of
    thousands of times per second, producing a multi-gigabyte
    `retrotool.log` and ~1.5 s/frame emulation. The log file is now kept
    open, and exception/compile-failure logging is capped at the first
    32 occurrences per JIT instance. Verified: the same Super Street
    Fighter II boot drops from >600 s (timed out) to ~34 s for 3600
    frames with a 16 KB log.
45. **Serial EEPROM (header type `$E8`) was unimplemented (16 Ton).**
    The game tolerates a missing chip (it loads bootleg defaults after
    its "IC CHECK ERROR" probe), so this only surfaced as lost
    persistence and a spurious error screen. The microwire protocol
    was characterised from the ROM routines at `$4A7A-$4D38`: the port
    is the single header byte at `$200001` (bit1 = SK clock idle-high,
    bit0 = DI on writes; DO on bit1 and ready on bit0 on reads), with
    an ASIC framing of preamble `03,02,00`, an 8-bit command
    (6-bit word address MSB-first + opcode `01` read / `00` write), a
    ready test (bit0 low), then 16 data bits MSB-first for reads
    (with the guest's unsampled inter-byte toggle pulse absorbed) or
    32 bits for writes (even/odd word pair in address order, partner
    word rewritten from the guest's read-back). `Bus` now implements
    that state machine over a 128-byte erased-to-`$FF` store that
    persists through the usual `.srm` path. Regression test:
    `eeprom_serial_protocol`. Verified: 16 Ton reaches Round 1
    gameplay headlessly (it also reached gameplay before, via the
    no-chip defaults, so behaviour is unchanged apart from the
    IC-check probe now passing).
46. **Even IO lanes returned `$FF`, misrouting sample-program boot
    paths (16-Bit Rhythm Land).** The boot stub at `$200` tests
    `$A10008`/`$A1000C` as longs and takes its full setup path (RAM
    clear, 488-byte handler-stub copy to `$FF0000`, handler-pointer
    install at `$2019C`) only when they read zero. Our `readIo`
    returned `$FF` for even IO addresses, forcing the alternate path
    whose VM entry derailed at frame 18 into a vector-4 fault storm
    (black screen). Even lanes now read `0x00`, matching reference
    emulators. Verified: Rhythm Land boots through its NOTICE
    screen to the title (identical to Fusion captures), and a
    byte-identical regression boot of Revenge of Shinobi (same-era
    Sega boot code) is unchanged; the full suite stays green.
47. **6-button pad TH counter never timed out (16 Ton help pages
    rolled on their own; Sonic trembled in place).** Genuine 6-button
    pads reset their phase counter when TH has not changed for
    ~1.5 ms, so a 3-button game's once-per-frame poll restarts at
    phase 1 every frame, while a 6-button detection sequence
    (rapid TH toggles inside one poll) still reaches the
    X/Y/Z/Mode phase. Our `Controllers` counter free-ran across
    polls, so with the launcher's default 6-button pad every third
    poll returned the phase-3 signature (bits 1-0 low), which
    16 Ton decoded as phantom Up+Down and its help pages
    (0/5-5/5) changed by themselves, with garbled transition
    frames while the page text was rewritten. Headless `retrotool`
    runs used a 3-button pad by default, which hid the defect.
    `Bus` now passes the 68000 cycle count to the pad ports and
    the counter resets after ~11500 cycles (1.5 ms at
    7.670453 MHz) without a TH edge. Regression test:
    `controllers_six_button_th_timeout_resets_between_polls`.
    Verified: replaying a hosted session's `input_movie.bin`
    headlessly with `MD_SIX_BUTTON=1` previously cycled the help
    pages continuously (76 text changes in 105 sampled frames)
    and now stays on page 0/5 (one change, the entry itself);
    one Down press advances exactly one page; Street Fighter II
    Turbo still detects the 6-button pad and its attract reaches
    PLAYER SELECT and the first fight with `MD_SIX_BUTTON=1`;
    Kega Fusion 3.64 shows the same static help pages (the
    marching-sprite parade under the text is present in both and
    is intentional). The same phantom Up+Down also hit Sonic
    (standalone and the 6-Pak launch): with the timeout disabled
    in a scratch build, Sonic oscillates around his start spot
    (shoe-x stuck at ~70-100 px, walk cycle running, no net
    progress) because every third poll brakes/reverses him; with
    the timeout he accelerates and scrolls the camera identically
    with `MD_SIX_BUTTON=1` and `=0` (frame-by-frame shoe tracking
    is byte-identical, and the IR interpreter matches the JIT),
    and a hosted run holding Right for
    393 frames traverses Green Hill at full speed with the level
    timer advancing at the correct rate. Pad traces confirm no
    phase-3 reads reach either Sonic during gameplay after the
    fix (remaining phase-3 reads are in menu scenes that poll
    several times per frame, as on hardware).

48. **TAS was shadowed by the CLR/NEG/NOT/TST catch-all
    (Caesar's Palace black reboot loop).** In `decoder.cpp` the
    `(op & 0xFF00) == 0x4A00` (TST) arm ran before the
    `(op & 0xFFC0) == 0x4AC0` (TAS) check, so every TAS encoding
    (bits 7-6 = 11, part of the opcode rather than a size field)
    failed size decoding and raised an illegal-instruction
    exception. TAS lowering, code generation and the `m68k_tas`
    helper already existed but were unreachable. Caesar's Palace
    calls `TAS.B (A0)` unconditionally during early init and all
    of its exception vectors jump to the reset entry, so the game
    sat in a permanent black-screen reboot loop under both the
    JIT and the interpreter. Fix: test TAS before the unary
    catch-all; `kRecompilerCacheVersion` bumped to 16. Regression
    tests: `decoder_tas_not_shadowed_by_unary_catchall` and the
    differential `jit_tas_sets_bit7_and_flags`. Verified: the
    original ROM with the consolidated slots script now reaches
    bet+spin pixel-identical to a one-byte TAS→TST diagnostic
    patch copy, and analysis reports COMPLETE with 0 unsupported.

49. **Line-A/Line-F exceptions were unimplemented (Warrior of
    Rome II black at init).** `$Axxx`/`$Fxxx` are genuine 68000
    exceptions (vectors 10/11) that push the instruction's own
    address as the return PC; handlers adjust the stacked PC by
    +2 and RTE back to the next instruction. Our decoder rejected
    both lines, so the JIT/interpreter raised vector 4 instead.
    Warrior of Rome II's system library dispatches services
    through Line-F ($FFnn, 41-entry table, vector 11 handler at
    `$CB6D4`), and its init calls `$FF1F` unconditionally — vector
    4 there jumps to the reset entry (all vectors restart), so the
    game sat on a black idle loop while VBlank/Z80 continued.
    Fix: decode Line-A/Line-F as Ok (new mnemonics, vectors 10/11),
    lower to a new `Op::LineException` terminator that pushes
    `guestAddress` (not the fallthrough, unlike TRAP) via
    `m68k_take_exception` in both the IR interpreter and x64
    codegen; the analyzer enqueues the fallthrough (handlers
    return there) while handlers themselves are seeded from the
    vector table. Cache version 17 (with defect 48). Regression
    tests: `decoder_line_a_line_f_exceptions` and the differential
    `jit_linef_exception_stacked_pc`. Verified: Warrior of Rome II
    boots through init to the title/Game selection/strategic map,
    and Zool's analyzer $Fxxx data word no longer reports
    unsupported.
50. **Self-loop blocks phase-locked interrupt delivery (V.R.
    Troopers SEGA-logo freeze).** Interrupts are taken between
    blocks. The SEGA-logo wait at `$65CC` re-reads the VBlank
    counter every iteration (`MOVE.W $A050,D0 / CMP.W $A050,D0 /
    BEQ` back to the MOVE), so the increment could only be
    observed if the interrupt landed between the MOVE and the CMP
    — inside a single multi-instruction block, where delivery
    never happens; both engines spun forever (the sibling waits
    in the same ROM branch to the CMP holding the old register
    value and worked). Fix: the IR builder pre-scans the
    fallthrough sequence and builds blocks that branch back to
    their own start one instruction at a time, putting a delivery
    boundary between every pair of instructions in such loops
    (cache version 17, with defects 48-49). Regression test:
    `jit_self_loop_blocks_are_single_stepped`. Verified: stock
    V.R. Troopers boots past the logo (Saban/Syrox/title/menu/
    story) into the first fight with no patch, matching the
    one-byte diagnostic-evidence run.
51. **68020 index scale applied to 68000 effective addresses
    (X-Men 2 black at boot).** The 68000 brief index extension
    has no scale field — bits 10-9 are reserved; scaling is a
    68020 invention. The decoder computed
    `scale = 1 << ((ext >> 9) & 3)`, so X-Men 2's fixed-point
    library stub `JMP -2(A0,A1)` (extension `$92FE`, reserved
    bit 9 set) landed at `$15C230` (a `MOVEM`) instead of
    `$15C22E`, raising vector 4 into the `$000220` spin stub;
    the screen stayed black from frame ~97 in both engines.
    Fix: indexed and PC-indexed EAs always decode `scale = 1`
    (cache version 18, with defect 53). Regression test:
    `decoder_indexed_ea_has_no_scale_on_68000`. Verified: the
    stock ROM boots through the attract cycle (snow demo,
    SEGA/MARVEL logos, copyright, title) into controllable
    Mission 1 gameplay (Gambit in the snow: Right/Left walk,
    B staff attack, C jump, Down crouch, Start pause), matching
    the in-memory diagnostic-patch evidence run.
52. **Z80 interrupt coupled to 68k VInt acceptance (Uncharted
    Waters boot deadlock).** `Machine::runFrame` asserted the
    Z80 INT line only inside the branch where the 68000 accepted
    IRQ6 (`intMask < 6`). Uncharted Waters' sound dispatcher
    writes a command, sets the Z80-RAM mailbox `$A0000D = 2`,
    then polls it with interrupts masked (`SR=$2700`); only the
    Z80 IRQ handler clears the mailbox, so with delivery tied
    to 68k acceptance the boot deadlocked on a black screen at
    ~frame 1400 (PC `$00268A`, both engines; the driver never
    enables YM timers, and `MD_YM_IRQ` modes made no
    difference). Fix: the VDP raises a one-shot Z80 VBlank edge
    (`takeZ80Vint`, set alongside the IRQ6 pending flag when
    register 1 bit 5 is enabled) and the machine asserts the
    Z80 interrupt from that edge independently of the 68k mask.
    Regression test: `vdp_z80_vint_edge_is_independent_of_68k_acceptance`.
    Verified: stock boot (no diagnostic pokes) reaches the
    title menu and, with the documented script, on-foot Lisbon
    town control, and a full SRAM save → continue round-trip
    passes stock (32 KiB `.srm` written at the Save confirm;
    CONTINUE restores the town at 9:30AM exactly).
53. **Optimizer constant tracker crossed mid-block loop heads
    (Power Monger name entry).** Under the JIT, entering a
    letter at name entry always wrote window-plane entry
    `$F565` (a fully transparent tile) at VRAM `$D396`
    regardless of cursor position, while the interpreter wrote
    the correct tile — the entered name was blank in JIT runs.
    The constant tracker assumed a value established before a
    loop still held inside it on later iterations. Fix: collect
    backward-branch targets that land inside the block and
    reset the known-constant array at those loop heads
    (cache version 18, with defect 51). Regression test:
    `interp_loop_head_not_constant_folded`. Verified: the JIT
    now enters `A` exactly like the interpreter (the remaining
    frame difference at the land view is animation phase only),
    and the welcome/land screens match.
54. **USP/SSP stack-pointer swap missing on mode changes
    (Nakajima F1 games derail).** The 68000 aliases A7: SSP in
    supervisor mode, USP in user mode. The emulator kept a single
    stack (`usp` was side storage never swapped), so Nakajima
    Satoru F1 Grand Prix's cooperative user-mode tasks died at
    frame 19: the TRAP #0 handler's `RTS` on the supervisor stack
    popped the task's wait count (`$012C`) as a return address
    and jumped into the ROM header (`$00012C`), parking in the
    vector-4 idle loop on a black screen in both engines. The
    sibling F1 Super License showed the same family (SETTING
    EXIT looping back, player race dying at its first TRAP #0
    yield). Fix: swap `a[7]`↔`usp` whenever the SR S-bit changes
    (`setSR`, used by RTE/MOVE to SR/ANDI/ORI/EORI to SR/STOP)
    and on exception/interrupt entry from user mode; the inactive
    pointer stays in `usp` for `MOVE USP` (cache version 19).
    Regression test: `usp_ssp_swap_on_mode_change`. Verified:
    F1 Grand Prix now boots through its intro to name entry,
    the setting/test-run menu, car-setting screen and race
    screens, and F1 Super License reaches its mode menu,
    qualifying results and test-run race screens in stock play.
55. **Sprite renderer excluded tables at `$FC00` (Art of
    Fighting fighters invisible).** The sprite fetch was gated
    by `satBase < 0xFC00`, but `satBase = (reg5 & 0x7F) << 9`
    legitimately reaches `$FE00` and Art of Fighting keeps its
    SAT at exactly `$FC00` (reg5=`$7E`), so no sprite was ever
    drawn even though SAT/VRAM/animation were all correct in
    dumpmem captures. Fix: drop the upper-bound guard (the table
    always fits by construction). Regression test:
    `vdp_sprite_table_at_fc00_renders`. Verified: both fighters,
    shadows and hit sparks now render in the first fight.
56. **Slam Dunk region-string halt.** The dump's region field is
    the non-standard `"1"`, which the version-register heuristic
    mapped to USA (`0x80`). The game checks `$A10001` bits 7-6,
    draws its "DEVELOPED FOR USE ONLY WITH NTSC MEGA DRIVE
    SYSTEMS" splash and halts in a masked-interrupt self-loop at
    `$000C7C` forever. Fix: `Machine::start` forces the Japan
    version (`0x00`) for `GameId::SlamDunk` (its JP release);
    no cache impact. Verified: stock boot (no `MD_VERSION`
    override) proceeds through intro/title/menus to live
    Exhibition play.

57. **JIT `NOT` materialized flags from stale host flags (Normy's Beach
    Babe-O-Rama derailed on unpause).** The x86-64 codegen for the IR
    `Not` operation emitted `notReg` followed by `flagsNZClearVC`, but
    x86 `NOT` does not affect the flags, so N/Z were materialized from
    whatever the preceding instructions had left. Normy's title-to-level
    sequence (`CLR.B` -> `NOT.B D1` at `$005214` -> `BEQ $0051EA`) took
    the fallthrough in the JIT while the interpreter correctly saw the
    byte NOT result `$00` (Z set, branch taken); blockdiff localized the
    first divergence to that block, and the JIT then derailed into a
    vector-4 storm at `$420800C` about two seconds after unpausing,
    while the interpreter played cleanly with identical scripts. Fix
    (cache version 20): `TEST` the result at the operand size before
    materializing N/Z, exactly as `TST` already did. Regression test:
    `jit_not_byte_flags_materialize_from_result`. Verified: Normy's
    unpaused first level now plays headlessly with zero exceptions
    (Normy on screen, the "30" HUD icon that rendered as a grey box in
    the JIT before), and the full suite stays green.

58. **VDP VBlank status flag was gated on the VInt enable bit
    (Mega-Lo-Mania boot stall, partial).** `Vdp::beginLine` only set
    status bit 7 (the VBlank/VInt flag) when register 1 bit 5 was set.
    On hardware the flag asserts at VBlank regardless of the enable
    bit (which gates only interrupt delivery); Mega-Lo-Mania writes
    reg1=$14 during init and polls bit 7 for its first VBlank before
    enabling anything. The flag now always asserts at the VBlank line;
    `vintPending_`/`z80VintPending_` remain gated on bit 5. Regression
    test: `vdp_vblank_flag_asserts_with_vint_disabled`. Verified by
    status-read tracing (the poll loop at `$0009E6` now exits once per
    frame) — but the game still does not reach its intro in ours: VRAM
    uploads land, yet CRAM stays zero and the main loop spins in its
    upload/upload-flag chain ($FF28E6/$FF3C00) while Kega Fusion shows
    the intro story screen within ~20 s. Mega-Lo-Mania remains a known
    issue below (unregistered); the remaining stall is in the game's
    upload-flag sequencing, not the status flag.

59. **Headerless ROMs were rejected before frame 0 (Zany Golf).**
    `validateRom` hard-rejected any image without a `SEGA` signature
    at `$100`, but the signature is header metadata the hardware never
    checks: Zany Golf's dump has executable trampoline code where the
    header would be (entry `$000CD4` jumps into `$100` dispatch) and
    boots in Kega Fusion (credits screen captured). A missing
    signature is now a validation warning: header fields are skipped
    (they would be read out of code bytes), and validity is decided
    by the existing reset-vector sanity checks. Regression test:
    `rom_validation_headerless_image`. Verified: Zany Golf now boots
    in Retro Recomp through the credits/title art ("Press start to
    begin") to hole 1 "Wacky Windmill" in playable aiming state,
    matching the Fusion boot.

60. **Phantom 2040 region-digit halt (stock black screen).** Its header
    region is the digit-only string "8" (bit 3). The version heuristic
    maps digit-only strings to USA (`0x80`, code 2), whose region table
    entry rejects bit-3-only regions, so the boot region check at
    `$02FA` falls into the unconditional self-loop at `$0464` (black
    screen, 46 blocks compiled, no input path). Kega Fusion shows the
    same split: black with a USA console, title menu with PAL (`-eur`).
    Fix (same per-game pattern as Slam Dunk, defect 56): report the
    PAL/export+PAL version `0xC0` (code 3, whose table accepts bit 3)
    for this ROM hash in `Machine::start`. Verified stock (no
    `MD_VERSION`): title -> story -> city map -> Stage 1 controllable,
    zero exceptions. (Note a PAL console reports `0xC0`, not `0x40`;
    `0x40` was also tested and halts identically to USA.)

61. **Might and Magic III battery-RAM probe (new-game halt).** The
    dump's header declares no SRAM (the `$1B0` "RA"/range fields are
    spaces), so the bus maps none and the game's new-game init dialog
    loops forever on "Could not initialize Battery RAM." Fix (same
    per-game pattern): for this ROM hash, `Machine::start` forces the
    standard 64 KiB byte-odd battery window `$200001-$20FFFF` (type
    `$F8`) into the header before `Bus::init`, so the existing SRAM
    path (including `.srm` persistence) applies. Verified: new game
    proceeds past the dialog to the first-person town view with the
    default party portraits. (The dump is 2 MiB + 16 KiB with a
    byte-doubled trailing tail beyond the declared ROM end; it is not
    needed for the probe to pass.)

62. **STOP never woke on a pending interrupt (Slaughter Sport permanent
    black screen).** Both dispatch loops checked `state_->stopped`
    before delivering the pending interrupt the frame loop had already
    consumed from the VDP (`takeVint()`/`takeHint()` at the line-start
    delivery check), so a CPU parked in `STOP` dropped every interrupt
    forever: Slaughter Sport sat in its idle loop at `$000274` from
    boot (CRAM zero, Z80 never started, no exceptions), and the same
    ordering explains the HardBall '95 logo stall from the previous
    batch. Fix: in `Jit::run` and `Machine::runCpuInterpreted`, deliver
    (or, for a request at/below the mask, wake without taking, per
    68000 STOP semantics) before honouring `stopped`. Regression test:
    `jit_stop_wakes_on_pending_interrupt`. Verified: Slaughter Sport
    now boots through its attract high-score screen into the arena
    gameplay (PAUSE overlay from scripted Start pulses), and the full
    suite stays green. Super Off Road / Shadow of the Beast share the
    `$A11100` poll class but their ROMs were not in the current folder
    to retest; their polarity conflict remains documented at their
    bullets in the previous batch.

63. **Vector PCs not masked to 24 bits (Tecmo Super Hockey black boot,
    Tecmo Super NBA Basketball input death).** `m68k_take_exception`
    and `m68k_take_interrupt` loaded the vector-table long into `s.pc`
    unmasked and the dispatchers keyed blocks on the raw 32-bit value.
    Tecmo Super Hockey stores the vector number in the top byte of
    every vector entry (`$1E000802` for VInt) and relies on the 24-bit
    bus truncating the handler address to `$000802`; the raw PC missed
    the ROM image, block building failed and the guest looped on vector
    4 from the first VBlank (black screen, VDP frame stuck at 10, Z80
    never started). Tecmo Super NBA Basketball's input dispatcher
    (`MOVEA.L 0(A2,D1.W),A2` at `$35566` then `JSR (A2)`) loads
    handler PCs such as `$0203562E` whose garbage top byte defeated
    block lookup, so the first menu input faulted on vector 4 and froze
    the VDP frame counter at 8301 while the mode menu stayed on screen.
    Fix: mask vector fetches with `& 0xFFFFFF` in both exception paths,
    canonicalize PC to 24 bits in `Jit::get`/`Jit::compile`, and use
    the canonical 24-bit mirror base (`pc24 & 0xFF0000`) for work-RAM
    code in `Jit::selectImage` and `Machine::runCpuInterpreted` so a
    `$FFFFxxxx` register PC and its `$00FFxxxx` bus form share blocks.
    `kRecompilerCacheVersion` 21. Regression tests:
    `jit_vector_pc_masked_to_24bit` and
    `jit_movea_indexed_base_is_destination` (JIT and interpreter agree
    on `MOVEA.L 0(A2,D1.W),A2` with A2 as base and destination).
    Verified: Tecmo Super Hockey boots stock through the title/control
    menus, division and team selects into live 1P-vs-CPU hockey (faceoff
    dropped, players moving); Tecmo Super NBA Basketball reaches the
    live court (Knicks-76ers, clock 03:14); full suite green.

64. **Long `Dn,<ea>` ALU forms decoded with size 3 (EA football family
    VDP queue corruption: black freeze or static noise).** The shared
    line-8/9/B/C/D opmode decoder computed the destination-EA size as
    `opmode - 3`, giving 1, 2, 3 for opmodes 4-6 instead of 1, 2, 4:
    the long forms of `ADD/SUB/OR/AND/EOR Dn,<ea>` and `CMPM` reported
    `size = 3`. Arithmetic masked anything not 1/2 as 32 bits so data
    results looked right, but the IR stored `accessSize = 3` on the
    memory operand and both backends used `accessSize` as the
    post-increment/pre-decrement byte step: `ADD.L D2,(A5)+` advanced
    A5 by 3 bytes instead of 4. The 1994-96 EA football engine builds
    a per-frame VDP transfer queue at `$BD3A` with
    `MOVE.L #base,(A5); ADD.L Dn,(A5)+; MOVE.W len,(A5)+; MOVE.W dst,(A5)+`;
    one byte of drift per entry misaligned the queue, and the VBlank
    drainer (handler `$1B9FA`, drain `$1BA86`) eventually popped a
    zeroed descriptor and issued a 64K-word DMA from ROM 0 to VRAM 0
    every frame (CRAM zeroed, black screen; from the no-team-selected
    branch static noise), with the 68k alive in the DMA loop and zero
    CPU exceptions. Fix: `1u << (opmode - 4)` in all six places (OR,
    SUB, CMPM, EOR, AND, ADD). `kRecompilerCacheVersion` 22.
    Regression tests: `decoder_long_dn_to_ea_sizes_are_four` (decoder
    returns .B/.W/.L byte sizes including CMPM.L) and
    `jit_add_long_memory_postincrement_steps_by_four` (JIT and
    interpreter step A5 by 4 and place the `MOVE.W` queue fields at
    +4/+6). Verified: Madden NFL '94 reaches the kickoff return and the
    scrimmage play-call screen, Madden NFL '95 reaches the live kickoff
    field, Madden NFL '96 reaches live scrimmage play, and Bill Walsh
    College Football '95 passes the gameplay load — see each game's
    bullet for the verified depth — with zero exceptions. This also
    explains the earlier unregistered Bill Walsh College Football '96
    stall (PC `$011A3A` polling status bit 1 inside the `$017C06` DMA
    descriptor flush) documented in the previous batch.
65. **Z80 /INT gated on the 68000 VInt enable (Chiki Chiki Boys stage
    path, Championship Pro-Am pre-race stall).** The VDP asserted the
    Z80 VBlank interrupt edge only when register 1 bit 5 was set. Bit 5
    is the 68000 vertical-interrupt enable: the Z80's /INT line is
    asserted by the VDP every frame for one scanline and cannot be
    disabled by any VDP register setting (Charles MacDonald, VDP
    hardware notes). Chiki Chiki Boys and Championship Pro-Am run their
    sound drivers with bit 5 clear for long stretches, so the Z80
    missed VBlank interrupts it receives on hardware. Fix: the Z80 edge
    (`z80VintPending_`) is set at every VBlank; bit 5 still gates only
    `vintPending_` (IRQ6). Regression test:
    `vdp_vblank_flag_asserts_with_vint_disabled` now also requires
    `z80VintPending()`. Verified: the previous Chiki Chiki Boys menu
    chain now reaches Stage 1 with controllable movement (a 20-frame
    Right hold shifts the player and starts the camera scroll, HUD
    unchanged; A changes the sprite state), and Championship Pro-Am
    passes the pre-race stall without the VDP register poke. Note that
    the fix changes Z80-driver behaviour in every game whose driver
    runs with bit 5 clear, so cross-batch regressions are possible;
    in-batch captures were re-checked (Cyborg Justice unchanged).
66. **Window plane overlaid plane A instead of replacing it (Dick Tracy
    duplicate HUD when scrolling).** Inside the window region the VDP uses
    the window nametable *instead of* plane A (Charles MacDonald; the window
    acts as a replacement for plane A). The renderer fetched plane A anyway
    and let a transparent window pixel show it through, a workaround added
    with the 3 Ninjas Kick Back fix. Dick Tracy programs the window nametable
    at `$F000` and plane A at `$E000` in 64x64 mode with VSRAM `$0100`:
    plane-A rows 32-35 alias `$F000-$F1FF` (the window HUD rows), so whenever
    hscroll was nonzero the alias of the HUD appeared shifted by the scroll
    (e.g. `-82 px` in attract mode, `-277 px` while walking) under the real
    HUD, turning `SCORE 0` / `STAGE 1-A` into overlapped garbled text. Kega
    Fusion 3.64 keeps the HUD clean while scrolling. Fix: inside the window
    region only the window nametable is fetched; a transparent window pixel
    falls through to plane B, sprites and the backdrop. The existing window
    priority tiers are unchanged. Regression test:
    `vdp_window_replaces_plane_a_with_transparent_window` (replaces the old
    `vdp_window_transparent_pixel_shows_plane_a` expectation). Verification:
    Dick Tracy's scripted Stage 1-A frame 3400 with Right held now renders
    the same clean HUD as Fusion; Golden Axe I (3000f attract gameplay HUD)
    and Sonic The Hedgehog (2500f Green Hill HUD) frames are pixel-identical
    to the pre-fix binary.
67. **Reference interpreter charged block cycles after the block (EA Hockey
    JIT/interpreter divergence).** Generated blocks add their cycle count in
    the prologue (`emitAddCycles(b_.cycles)`), so helpers executed inside a
    block observe the end-of-block cycle position. The interpreter instead
    called `executeBlock` with the block-start cycle count and added the
    block cycles afterwards. EA Hockey's live match reads the VDP HV counter
    at `$00E1E8`/`$00E1F0`/`$00E20A`/`$00E212` (`MOVE.W $C00008,$DAE0.W`)
    to seed its RNG: the JIT stored HV word `$E9A8` and the interpreter
    `$E952` at frame 3600, so RAM `$DAE0/$DAE2` diverged, followed by 21 RAM
    bytes at 6380 and a different match picture by 6600. Both engines stayed
    playable with zero exceptions. Fix in `Machine::runCpuInterpreted`:
    charge `built.block.cycles` before `executeBlock` and compute
    `totalCycles` from the pre-block value (matching JIT exactly). No
    generated code changed, so the cache version did not change. Regression
    test: `interp_and_jit_hv_read_agree_inside_block` (a tiny ROM reads HV
    twice in one block and stops). Verified: EA Hockey full script to frame
    6800 now ends with the same PC (`$00C794`) and a 0-pixel JIT/interpreter
    framebuffer diff; frame-by-frame CPU/RAM comparison from 3500 through
    6399 shows no divergence.
68. **SN76489 PSG period 0 clamped to 2 (After Burner II 22 kHz buzz).**
    The PSG tone counter is 10-bit; a period register value of 0 wraps like
    1024 and gives the lowest tone (~109 Hz at the 3.579545 MHz PSG clock),
    not the highest. `Psg::generate` clamped every period below 2 to 2 and
    also mutated `tone.period`, which corrupted later 10-bit frequency
    writes. After Burner II's driver writes period 0 on a tone channel; the
    clamp turned it into a full-volume 22.05 kHz near-Nyquist square wave
    that dominated the audio capture (RMS ~3840, FFT peak 22050/22039 Hz).
    Fix: use a local `period = tone.period ? tone.period : 1024u` without
    mutating the register. Regression test:
    `psg_period_zero_is_lowest_tone_1024` (48,000 samples at 48 kHz yield
    ~218 transitions, not ~48,000). Verified: After Burner II's 2600-frame
    WAV is now dominated by the 109 Hz fundamental (and its harmonics), FM
    channels still active, zero clicks/dropped samples.
69. **VRAM copy DMA treated as a word transfer (F-15 Strike Eagle II
    corrupted page-flip cockpit and title).** F-15 Strike Eagle II uses a
    double-buffered 64-row plane pair (both planes at `$E000`, VSRAM
    alternating `$0040` and `$0120`) and fills page B with a VDP VRAM copy
    DMA from page A (`$09CC8E`: source `$E400`, destination `$F200`, length
    `$0E00`, auto-increment `$01`). On hardware VRAM copy DMA is
    byte-granular: registers 19/20 count **bytes**, the source address
    advances by one byte per step, and the destination advances by register
    15 (1 byte here; Genesis Plus GX `vdp_dma_copy`). `Vdp::dmaCopy`
    instead treated the length as words, read words at `source + i*2`, wrote
    words with `dest += reg[15]`, and overlapped the source with the
    destination; page B rows 49-63 stayed pattern-like garbage and the
    cockpit alternated every ~8 frames between a clean instrument panel and
    a corrupted one, with similar scrambled title/menu fragments. Fix:
    byte-by-byte copy loop (`vram_[d] = vram_[s]; s++; d += reg[15]`).
    Regression test: `vdp_vram_copy_dma_is_byte_granular`. Verified:
    F-15's cockpit frames 4300/4480/4500/5000 no longer alternate with the
    corrupt instrument panel and match Kega Fusion 3.64 (USA country)
    captures (`build/fusion9/f15_cockpit1..3.png`). Investigating the
    remaining missing title/name-entry text exposed defect 70.
70. **JIT MOVEM load re-read the base register after loading it (F-15 Strike
    Eagle II title/name-entry text missing on JIT only).** F-15's tile
    decompressor at `$0DD504` executes `MOVEM.L 10(A0),A0-A3` (mask `$0F00`)
    with the base register A0 inside the mask. The interpreter computes the
    effective address once and reads all four longs from the original
    `A0+10`; `Codegen::lowerMovem` recomputed the address from the state
    register for every slot, so after loading A0 from the first slot the
    remaining A1-A3 were read from the loaded value as an address. Result:
    the JIT left the title menu, name entry, pilot/weapon menus and other
    bitmap-font tiles empty while the reference interpreter rendered the
    full text (and JIT versus interpreter already diverged at boot frame 293,
    block 7289). Fix in `lowerMovem`: when the base register is in the mask,
    materialize the original effective address into callee-saved R12 before
    the loop and address each slot as `R12 + slot*size`; postincrement still
    leaves the advanced address in the base register and non-postincrement
    keeps the loaded value, matching the interpreter/M68000 semantics. This
    changes generated code, so `kRecompilerCacheVersion` is bumped from 22 to
    23. Regression test:
    `jit_movem_load_base_register_in_list_uses_original_base` (loads A0-A3
    from `10(A0)` and checks all four values). Verified: F-15 frame 1800 is
    pixel-identical between JIT and interpreter with the full name-entry
    text, blockdiff frame 293 is identical, and title/menu/cockpit captures
    match Fusion (`build/fusion9/f15_title..f15_cockpit3.png`).
71. **YM2612 status read cleared timer flags (Ambition of Caesar silent).**
    A hardware check against the YM2612 timer model and Kega Fusion 3.64
    showed the emulator's `Ym2612::read` was acknowledging and clearing the
    timer overflow flags on every status read. On the chip, reading the status
    port returns the latched flags unchanged; only writing the matching reset
    bit (bits 5/4 of register `$27`) clears a flag, and that reset bit
    self-clears while the timer keeps running. Ambition of Caesar's sound
    driver polls status bit 1 in its Z80 loop; reading cleared the flag before
    its song loader had a chance to latch it, so every tick was skipped, no
    FM channel was keyed on (`keyon_ch=0,0,0,0,0,0`), and the whole game was
    silent (`peak=0` over 4,600 frames). Fix: `read` returns `status_` without
    modifying it; `$27` writes clear the matching flag, store the mode without
    the self-clearing reset bits, and keep the timer running. `MD_NO_READ_CLEAR`
    is no longer needed. Regression test:
    `ym2612_status_read_keeps_timer_flag_until_reset_bit`. Verified: Ambition of
    Caesar now keys FM channels 2-6 and produces audio (frame 1200:
    `peak=6179 rms=1510`, 242 key-ons; previously `peak=0`). Kega Fusion 3.64
    captured title audio from the same ROM (WAV `fusion_check.wav`, peak 3553);
    Sonic 3's 9,000-frame run was unchanged by the fix (identical CPU, Z80
    state, key-on counts and audio-probe totals).
72. **Headerless ROMs with a reset stub at `$100` were rejected.** Aq Renkan
    Awa (`…ff39`) is a valid headerless C&E dump (no `SEGA` at `$100`): reset
    SP `$00FFFFFE`, reset PC `$00000100`, and `$100-$1FF` holds a real 68000
    reset stub that copies `$12E-$1FF` to work RAM at `$FF0000` and jumps
    there. The validator and analyzer required the reset entry to be `>= $200`
    (the usual code start after a 512-byte header), so `info` warned, `recompile`
    failed with "Reset vector is outside the ROM", `analyze` exited 3 with no
    report, and `boot` refused the image before execution. Fix: define
    `kMinRomCodeAddress = 0x100` in `megadrive/rom.h` (the 64 exception vectors
    occupy `$000-$0FF`; executable code may start immediately after them) and
    use it in `validateRom`, `recompileRom`, and the recursive-descent
    analyzer (`analysis.cpp` entry check, work-list filter, block loop, branch
    targets and exception-vector follow). Regression coverage in
    `tests/test_rom.cpp` (`rom_validation_headerless_image`) validates and
    analyzes a synthetic headerless ROM entering at `$100`. Verified on the
    original untouched file: `info` no longer warns about the reset vector,
    `analyze` runs (19,258 instructions, 1,937 blocks, 0 truncated, one
    unexecuted data site `$023696`, INCOMPLETE), `recompile` completes (1,936
    blocks, 471,290 native bytes), and the 5,600-frame scripted run reaches the
    classroom quiz with zero exceptions and matches the validation-bypass
    copy. No code generation changed, so the cache version stays 23.
73. **European PAL header mapped to the invalid `$40` version value (ATP
    Tour Championship boot halt).** The version register at `$A10001` encodes
    bit 7 = overseas and bit 6 = PAL: Japan NTSC = `$00`, USA/export NTSC =
    `$80`, Europe/export PAL = `$C0`. `Machine::start` mapped an E-only header
    to `$40` (domestic PAL, a combination that does not exist) and set the
    VDP PAL flag only for `version == $40`. ATP Tour Championship checks the
    byte and halts forever on `"DEVELOPED FOR USE ONLY WITH PAL AND FRENCH
    SECAM MEGA DRIVE SYSTEMS."` (`CMPI.B #$C0,D7` at `$003344`, loop at
    `$003370`); a validation `MD_PATCH` changing the check to `$7EC0`
    confirmed the game itself then runs normally. Fix: map E-only headers to
    `$C0` and derive the VDP PAL flag from bit 6 (`(version & 0x40) != 0`),
    which also makes the existing Phantom 2040 / Asterix `$C0` overrides
    drive the VDP PAL status bit. Regression test:
    `console_version_reports_export_pal_for_europe_header` (E→`$C0`,
    U→`$80`, J→`$00`, VDP `pal()` true, `$A10001` read `$C0`). Verified:
    ATP Tour Championship now boots stock (no `MD_PATCH`) through title/Main
    Menu/Game Setup into the Exhibition grass-court match at frame 7200 with
    the same PC `$01056A` and a pixel-identical screenshot
    (`final_stock7200.bmp` vs the patched `final_base7200.bmp`, 0 pixels);
    PAL regressions F1 World Championship (Brazil GP race frame 9200),
    Phantom 2040 (title menu frame 1200) and Asterix and the Power of the Gods
    (legal/title frame 1200) render normally.

## Optimizer defect found and fixed (root cause of the garbled artwork)

The VDP, CPU and DMA were all faithful; the corrupted pictures came from the IR
optimizer. Its constant tracker did not treat shifts/rotates as writing their
destination register, so after `MOVEQ #1,D2` it still believed `D2 == 1` across
`LSL.W D1,D2`. The following `SUBQ.W #1,D2` was therefore folded into `MOVE #0,D2`,
destroying the LZ mask used by the tile decompressor at `$003F8A`. Every tile
decompressed past that point used a zero mask and produced noise.

The fix invalidates the tracker for shifts/rotates, bit-modify operations, `Scc`,
`MOVE from SR/CCR`, `EXG`, and register-loading `MOVEM`/`MOVEP`. The optimizer now
emits `SUBQ #1,D2` correctly and the decompressor output matches an independent
Python simulation. `kRecompilerCacheVersion` is 11.

A regression test (`ir_constant_fold_must_not_cross_shifts`) executes
`MOVEQ #1,D2 ; LSL.W D1,D2 ; SUBQ.W #1,D2` and requires `D2 == (1<<D1)-1`.

## Runtime observations

Using `retrotool boot` (headless, no D3D/WASAPI), at 40,000 frames (about 11 minutes
of emulated time) the machine no longer resets:

- Work RAM holds a live game state; `$FF0022` (the main-loop tick) reaches `$9BDD`
  and keeps counting.
- CRAM holds a full palette (49+ non-zero entries).
- The intro story screens render with legible text over the night-forest/moon
  artwork.
- The title screen renders correctly: gold `SHINOBI` logo, `Return of the Ninja
  Master`, `PRESS START BUTTON`, the ninja portrait and `© 1993 SEGA`.
- The title menu (`GAME` / `OPTIONS`) and the `OPTIONS` page render correctly when
  driven with scripted controller input.
- The attract-mode gameplay renders correctly, including the window-plane HUD
  (`LIFE` bar, item counters, `pts`), the player, enemies and the water/sky scene.
- The Z80 driver starts at `$0000`, runs from Z80 RAM, and receives interrupts.
- VRAM, CRAM and VSRAM are written by both CPU and DMA.
- Round 1 gameplay (forest, lava cavern, waterfall cavern, boss) was recorded in
  the game window and replayed headlessly with `retrotool MD_MOVIE=`; the replay
  reaches the boss and keeps running, which is how the `MOVEM` JIT defect was
  found and verified.

Video output was compared against Kega Fusion 3.64 running the same ROM with the
country set to USA: the title screen, intro story screen and attract gameplay
match the reference renderer.

### Region/version register

The 68000 reads `$A10001` and stores bits in `$FF0021`. The header's region string
is `U` (USA/export). The model maps `J` to Japan (`$00`), `E` (E-only) to
export PAL (`$C0`; bit 7 overseas + bit 6 PAL), and everything else (including
`U`/`UE`/`JUE`) to export NTSC (`$80`), which is the path that boots correctly
for this image. `MD_VERSION` overrides it for experiments.

## Remaining compatibility issues

- VDP FIFO stalls and exact Z80/YM timing are not implemented. Standard
  interlace (mode 1) renders progressively; double-resolution interlace
  (mode 3) renders a single field (see defect 26).
- Sonic the Hedgehog (verified dump, `1b7f6635...`) boots to the SEGA screen
  and recompiles completely. The SEGA screen, title screen and the start of
  Green Hill Zone now render with correct colours: the CRAM contents match
  the ROM palette tables word for word and the title screen matches the
  Kega Fusion 3.64 capture in `build/` (the earlier wrong colours were the
  RMW defect 16 below, not a VDP palette problem; the repeated black dashes
  first reported after that fix were the DMA fill defect 17). The SEGA
  screen voice sample and Green Hill music now play (defects 18-20).
  Manual movement past the Green Hill start area is now validated
  headlessly and hosted (acceleration from standstill, camera
  scroll, level timer; identical with 3-button and 6-button pads
  after defect 47 — before it, a 6-button pad made Sonic tremble
  in place). Full-level completion is not yet validated. Its
  analysis reports two undecodable data words that are never
  executed; if they were, the CPU raises an illegal-instruction
  exception.
- Sonic the Hedgehog 2 (verified dump, `07329f45...`, registered in
  `megadrive/game_id` as `GameId::Sonic2`) boots to the SEGA screen (voice plays), the title
  screen renders correctly and the title/level music now plays (defects
  22-24). Manual 1P gameplay in Emerald Hill renders correctly (including
  scrolling/streaming with scripted right+jump input). The idle attract
  demo now renders correctly (defect 26): it runs the two-player
  split-screen in interlace double-resolution mode (register $0C = $87,
  HInt at `$000F48` switching plane A to the `$A000` copy, a separate
  VScroll pair and a 320-word SAT DMA at field line 108, restored in
  VBlank), which the renderer now implements as a single field. At
  matched camera positions the frame matches a Kega Fusion 3.64 capture
  of the same demo (both viewports with sky/clouds/ocean, HUD, player
  sprites and rings); earlier dumps compared cell by cell against a
  Fusion savestate showed the VRAM data itself was always identical, so
  the previous loader-destination hypothesis was wrong.
- Sonic the Hedgehog 3 (verified dump, `d6404843...`, registered in
  `megadrive/game_id` as `GameId::Sonic3`) boots to the SEGA screen (voice
  pitch/rate matches Fusion), the title screen and the attract demo
  (Angel Island → Marble Garden) render correctly, and long WAV captures
  measure title/demo music tempos matching Fusion throughout the cycle
  after defect 29. 1P gameplay past the intro flight is not yet
  validated.
- Golden Axe III (verified dump, `9b679486...`, registered in
  `megadrive/game_id` as `GameId::GoldenAxe3`) boots through the SEGA logo
  and intro to the title screen — logo, PRESS START and the
  1P/2P/VS/OPTIONS menu render correctly (the title logo's top rows were
  clipped until the DMA timing of defect 36 was modelled; its title
  handler's delay loop + DMA bursts gate the display-enable write) —
  and the attract demo plays. An EXTRAS entry below OPTIONS is
  installed by native hook for this ROM. Gameplay past the title and
  attract screens is not yet validated.
- 3 Ninjas Kick Back (verified dump, `8cfdc448...`, GM T-113076-00 region
  U, registered in `megadrive/game_id` as `GameId::ThreeNinjasKickBack`) boots
  through the title and player-select screens into the first level after
  defect 37: the stage renders, the player walks and jumps (scripted
  input) and the HUD timer runs. The HUD (portrait/lives, globe and
  counter icons, item boxes and the centre timer) now matches the
  Kega Fusion 3.64 captures after defect 38. The gameplay runs in
  H32 (256px) mode,
  whose framebuffer borders the presentation now crops. An **EXTRAS**
  entry below OPTIONS is installed by native hook for this ROM (the menu
  is a chain of per-item routines at `$92D44` linked through `$FFFF0214`,
  with text and cursor drawn as 16px glyphs into the plane shadow buffer
  at `$FFFF0414`; the page is drawn into plane-A VRAM with the queued
  uploads suppressed while it is open). Later levels and the two-player
  mode are not yet validated.
- Streets of Rage (verified dump, `dd44f120...`, MK 00001019-00 region
  JUE, registered in `megadrive/game_id` as `GameId::StreetsOfRage`) boots
  through the SEGA logo, intro story, title, mode select and character
  select into Round 1 (Pine Pot / Breakfast Diner street). Scripted
  input (`5400:128:3,5800:128:3,6300:8:3,6400:128:3` from power-on)
  selects Axel; walking scrolls the camera, grapple/combat scores
  (000500 by frame 9500), the timer counts down and `MD_EXC=1` runs
  produce zero exceptions. Stage music is present (audio probe: FM
  channels 1-5 and the DAC active). Kega Fusion 3.64 captures of the
  title and attract Stage 1 match our rendering, including the TIME
  label sitting partially clipped at the top HUD edge (faithful to
  the original) and the A-button star special (flame dash spending
  the S stock). The converted release executable boots to the story
  screen at a paced 60 FPS. Later rounds, two-player mode and the
  OPTIONS contents are not yet validated. An **EXTRAS** entry below
  OPTIONS is installed by native hook for this ROM: the mode-select
  step handler at `$1104` draws the label at plane-A row 17 (raw font
  tile indices), the wrap hooks at `$1598`/`$1608` extend the
  four-entry cursor (word at `$FFB840`, pad-type skip of index 1
  preserved), and confirming EXTRAS opens the host settings page on
  plane A. Verified headlessly with `MD_MOD_EXTRAS=1` (label/cursor,
  page navigation, B back to OPTIONS, original OPTIONS intact).
- Streets of Rage 2 (verified dump, `4a314edb...`, GM MK-1054-00 region
  U, registered as `GameId::StreetsOfRage2`) boots through the SEGA
  logo, story pages, title, menu and player select into Round 1
  Stage 1 (Grand Murk). Scripted Start presses at frames
  5000/5400/6000 reach gameplay by frame 6300; walking/right scroll,
  punch (B), jump (C), special (A), enemy health bars and idle
  death/respawn are verified, stage music is present, and a JIT run
  and an interpreter run produce a byte-identical gameplay frame
  (0/71,680 pixels differ). Static analysis reports three
  undecodable sites that are jump-table data after `RTS` (never
  executed; exception runs stay silent). Kega Fusion 3.64 title and
  attract Stage 1 captures match our rendering. Later rounds and
  two-player mode are not yet validated. An **EXTRAS** entry below
  OPTIONS is installed by native hook for this ROM: the post-wait
  tick hook at `$6778` extends the wrap over five entries (cursor
  word at `$FFFC18`, P2 range 1-4 preserved), the dispatch hook at
  `$6878` opens the host settings page on plane B (cells
  `$8760 + ASCII`), and the `$6726` guard keeps the added index out
  of the dormant `$FC6D` cursor reset. Verified headlessly with
  `MD_MOD_EXTRAS=1` (label/cursor arrow, page navigation, B back to
  OPTIONS, original OPTIONS intact).
- Streets of Rage 3 (verified dump, `c29f54a1...`, GM MK-1539-00
  region U, registered as `GameId::StreetsOfRage3`) boots through
  the SEGA logo build-up, story newspaper, attract Bar demo,
  character bios and Top 10 screens; scripted Start presses at
  frames 4100/4350/4750/5850 reach the Stage 1 intro dialogue and
  warehouse gameplay from about frame 9200. Walking/camera scroll,
  attack scoring (score 380 by frame 13000), damage, death and
  respawn are verified with no exceptions, and the audio probe
  shows FM channels 1-5 plus the DAC sounding in the stage. Static
  analysis reports three undecodable data sites after `RTS` (never
  executed). Kega Fusion 3.64 captures of the attract Bar stage,
  story, bios and Top 10 screens match our rendering (the Top 10
  rank-glyph overlap is an animation frame present in both).
  Gameplay past the first arena, later stages and two-player mode
  are not yet validated. An **EXTRAS** entry below BATTLE is
  installed by native hook for this ROM, leaving the original
  entries untouched: the tick hook at `$13D30` draws EXTRAS at
  plane-A row 19, the four move hooks extend the cursor words to
  0..8 (P2 still skips index 0), and a placement hook at `$13F64`
  supplies the row-19 cursor Y the game's Y table cannot provide
  (indexing it for word 8 previously left the arrow invisible).
  The host settings page is drawn on plane A with the game's
  fixed-order font. Verified headlessly with `MD_MOD_EXTRAS=1`
  (label/cursor on every entry incl. BATTLE, page, B back to
  OPTIONS, and the original OPTIONS and BATTLE entries still
  dispatch correctly).
- Contra Hard Corps (verified dump, `f8feee8e...`, GM T-95106-00 region
  UJ, registered as `GameId::ContraHardCorps`) boots through the SEGA
  and KONAMI logos, the title logo build-in, the 1 PLAYER menu and
  character select (Ray confirmed with A) into the briefing screens
  (three pages advanced with B; no auto-advance) and Stage 1, where
  Ray is controllable (B shoot, C jump, Up aim up, Down prone) with
  zero exceptions headlessly. Kega Fusion 3.64 captures of the title
  menu, character select, briefing pages, Stage 1 HUD and attract
  demo match our rendering; the briefing banner's truncated `EMER`
  text and the scrolling garbage rows during page transitions are
  present in both. After defect 40 the compiled-block count is
  stable (3,309 blocks at frames 5000 and 30000). Later stages,
  weapon pickups (the A-button function at spawn was inert in ours;
  Fusion's A marker behaviour at pickups is not yet compared),
  two-player mode and an audio comparison are not yet validated.
- Gunstar Heroes (verified dump, `f177810c...`, GM MK-01077-00 region
  U, registered as `GameId::GunstarHeroes`) boots through the SEGA and
  TREASURE logos and the opening movie to the title screen (Start
  accepted in a narrow window around frame 4500-4750), the 1 PLAYER
  menu, weapon select (FREE SHOT/FIXED SHOT, `VITALITY 100`), stage
  select and into Stage 1, where Red is controllable (B shoot, C jump;
  A alone is inert at spawn and does not confirm a stage) with zero
  irreversible stalls headlessly. Kega Fusion 3.64 captures match,
  including the dark right-hand (2P) weapon panel, the darkened
  stage-select thumbnails 2-4, Red travelling alone (no partner AI in
  1P mode) and the `PRESS 2P START BUTTON` HUD prompt. The three
  static-analysis undecodable sites from the other games do not occur
  here (analysis is COMPLETE). Later stages, the scaling bosses,
  two-player drop-in, OPTIONS contents and an audio comparison are
  not yet validated.
- Phantasy Star II (verified dump, `a0bd97f5...`, GM 00005501-02
  region UE, registered as `GameId::PhantasyStar2`) boots through the
  SEGA logo and title artwork; with SRAM working (defect 39) the
  backup-check dialogs are gone, the NEW GAME/CONTINUE/ERASE menu and
  the CONTINUE slot list are clean (matching Kega Fusion 3.64 with an
  absent `.srm`), and scripted New Game input (name entry confirmed
  empty, intro dialogs advanced with A/C) reaches controllable
  gameplay in the first town (Rolf by the land vehicle; Start opens
  the ITEM/STATE/TECH menu). Fusion captures of the menu, intro
  dialogs (including the dotless-`i` font glyphs) and town match our
  rendering. A real save-point round-trip (save, restart, CONTINUE)
  and gameplay past the first town are not yet validated; the `.srm`
  file written by a headless run is 8,192 bytes (header window
  `$200001-$203FFF` in byte-odd mode).
- Phantasy Star III (verified dump, `cb837a2b...`, GM 1303-01 region
  UE, registered as `GameId::PhantasyStar3`) boots through the staff
  cards, story panels and title; with SRAM working (defect 39) the
  title Start flow shows no save-slot menu for an erased SRAM and the
  message-speed confirm reaches controllable gameplay in Landen
  (walk/talk verified, C opens the Item/Techniq/Stats/Equip menu with
  Rhys HP 30/30 TP 0/0, matching Kega Fusion 3.64 captures). Two
  known rendering defects remain, both isolated by Fusion
  savestate/capture comparison: (a) in boxed text every space renders
  as a solid black square instead of the box background — VRAM byte
  comparison against a Fusion savestate at the story panel shows
  everything identical except font tile `$20` (ours all-zero, Fusion
  solid `$2222...`, the same value the font source buffer holds in
  Fusion but not in ours) and a few typing-phase bytes, so the loss
  is in our font upload/normalize path (`$73xx` routines), not the
  renderer; (b) during the New Game legend scroll (roughly frames
  13200-14400 after power-on) some text rows smear and a white bar
  flashes at the top of the frame, while Fusion renders the same
  lines cleanly over the planet picture. The wedding/castle sequence,
  save-point mechanics and later generations are not yet validated.
- Phantasy Star IV (verified dump, `511f35cc...`, GM MK-1307-00,
  region byte `4`, registered as `GameId::PhantasyStar4`) boots
  through the prologue narration to the title screen; with an erased
  SRAM the prompt box shows a single START entry (matching Kega
  Fusion 3.64 with no `.srm`; CONTINUE/OPTION entries appear only
  once SRAM data exists), and Start plus periodic A advances through
  the intro movie and cutscenes to controllable Chaz on foot in
  town/interiors. The non-standard `4` region byte runs through the
  export/US mapping and matches Fusion's presentation (English text,
  NTSC timing). Fusion captures of the title, prompt box, narration,
  cutscene dialogs and town match our rendering. The first job
  commission, first battle, a save-point round-trip and an audio
  comparison are not yet validated.
- Mortal Kombat (verified dump, `658547d3...`, GM T-81186 00 region
  JUE, registered as `GameId::MortalKombat`) boots after defect 41
  through the Acclaim copy-right logos, Probe logo, story crawl and
  title ("PRESS START") into the GAME START/OPTIONS menu, the Goro
  bio screens and the first fight (Kano vs Sonya; "FINISH HIM" and
  the CREDITS continue countdown reached with scripted attacks:
  B punch, C high kick, A block). Zero exceptions headlessly; JIT
  and interpreter frames are pixel-identical at the tested fight
  frame, and the audio probe shows the DAC voice samples active.
  Kega Fusion 3.64 captures of the story, streaks, choose-fighter
  grid, fight and continue screens match our rendering. **Known
  defect:** after GAME OVER time-out the return-to-title transition
  derails in both engines (frame ~6925: PC `$C00000`, SR `$AE80`,
  right after the post-GAME-OVER RAM clear, in the VBlank/HInt
  handler path; the JIT then crawls through garbage at `$C00000`
  and effectively hangs, the interpreter parks in the
  exception/RTE loop), while Fusion loops cleanly back to the
  attract sequence. The first fight and GAME OVER screen themselves
  are correct; later ladder opponents, fatalities and an audio
  comparison are not yet validated.
- Mortal Kombat II (verified dump, `e8d4514e...`, GM T-081346 00
  region JUE, registered as `GameId::MortalKombat2`) boots after
  defect 41 through the Acclaim logo and the slow title-logo fade
  into the `>Start`/`Options` title menu, the 12-portrait
  CHOOSE YOUR FIGHTER grid, the tower/ladder screen and the first
  fight vs CPU (Liu Kang vs Rayden/Sub-Zero depending on the run's
  RNG; attacks, health depletion, the CPU's FATALITY and the return
  to the title loop all verified headlessly, zero exceptions), and
  matches Kega Fusion 3.64 captures of the logo fade, select grid,
  ladder, fight HUD and title loop. No Kombat Kode screen appears
  in the 1P path (select → black load → ladder → fight) in either
  emulator. The exact A/B/C punch/kick assignment was not isolated
  headlessly (the CPU closes distance immediately); later ladder
  opponents, player fatalities and an audio comparison are not yet
  validated.
- Mortal Kombat 3 (verified dump, `d43f5fced...`, GM T-097116 00,
  region byte `4` → export/US NTSC mapping, registered as
  `GameId::MortalKombat3`) boots through the SEGA/Williams/Midway
  logo sequence and story/bios to the quotation card, title menu
  (`START GAME`/`OPTIONS`), the OPTIONS page, the 15-slot
  SELECT YOUR FIGHTER grid, CHOOSE YOUR DESTINY towers and the first
  fight (Shang Tsung vs Sonya/Jax by run; Subway stage), verified
  through round 2, the CPU kiss fatality, Continue (credits
  decrement) and GAME OVER, with zero exceptions. Button mapping
  verified empirically (A high punch, C high kick, B block,
  Start+Forward run, Down+A low punch, Down+C low kick sweep).
  Kega Fusion 3.64 captures of the logos, title, select grid
  (`KOMBAT ZONE: THE SUBWAY`), destiny towers and fight match our
  rendering. One timing sensitivity is documented rather than a
  rendering defect: the fight RNG at `$026938` mixes a `$C00008`
  H/V-counter read into its seed, and because native blocks add
  their cycles before executing while the interpreter adds them
  after, JIT and interpreter fights can diverge in CPU actions from
  frame ~4238 (identical menus/flow; both are valid fights).
  Dial-a-combo strings, animalities/mercies and an audio comparison
  are not yet validated.
- Revenge of Shinobi (verified dump, `168416f6...`, GM 00001105-00
  region JUE, registered as `GameId::RevengeOfShinobi`) boots through
  the SEGA logo, the lavender-wipe title build and the
  START/OPTIONS menu (TYPE 1: A ninjitsu, B attack, C jump) into
  controllable Stage 1 gameplay (walk, sword/shuriken attacks, jump,
  Ikazuchi ninjutsu, pause ninjutsu select), reaching a night
  sub-area and an indoor dojo area with scripted play, zero
  exceptions, and a pixel-identical JIT/interpreter frame. Kega
  Fusion 3.64 captures of the title, Stage 1 HUD, attacks and
  ninjutsu match our rendering (verify-in-Fusion items from the
  investigation: ninjutsu lightning-column timing vs the sky-flash
  frames we captured, and the sparse audio clicks with a silent PSG
  — the driver is YM-only). Later stages/boss are not yet validated.
- Shining Force (verified dump, `6c43b41b...`, GM MK-1312-00 region
  U, registered as `GameId::ShiningForce`) boots through the SEGA
  logo and auto-typing story to the title; Start goes straight to
  the wizard intro (no NEW GAME/CONTINUE menu is shown in either
  save state, in ours or expected from Fusion), dialogs advance
  with A/C (the king's in-game dialogs with C), and name entry
  accepts A/C letter entry. Battery SRAM works (defect 39): NEW
  GAME initialises an 8,192-byte `.srm` with the signature/template
  block and roster; rebooting with it still starts at the wizard
  intro (no explicit save was performed headlessly). Controllable
  Max is reached in the Guardiana castle exterior (~frame 24,500)
  with zero fault exceptions and clean text/dialog rendering
  matching Fusion captures; the first battle (exit route from the
  castle) was not reached by blind navigation and remains open, as
  does a real save-point round-trip.
- Shining Force II (verified dump, `9adf662d...`, GM MK-1315-00
  region U, registered as `GameId::ShiningForce2`) boots through
  the SEGA logo, title (Start-skip window ~600-1800f), witch naming
  (END + A confirms, empty name = default BOWIE) and the intro
  detail panels (B exits them) to controllable Bowie — in town via
  the SRAM-CONTINUE shortcut verified end-to-end for defect 39:
  a fresh `.srm` written on NEW GAME (roster table + signature)
  CONTINUE-loads the bedroom on reboot, skipping naming. Zero fault
  exceptions, JIT/interpreter pixel-identical at the tested dialog
  frame, and Fusion captures of the title, witch dialogs, naming
  prompt and throne-room intro match our rendering. The first
  battle (behind the school/castle/Ancient Tower story chain) and
  a NEW GAME restart with a save present (no title menu observed
  in either state) are not yet validated.
- Street Fighter II Turbo (verified dump, `ff6fd944...`, header
  title fields as stored, region U, registered as
  `GameId::StreetFighter2Turbo`) boots through the SEGA logo and
  title zoom to the GAME START/V.S./OPTION menu, PLAYER SELECT,
  VS screen and a controllable first fight vs CPU (Ryu vs Chun-Li
  deterministic headlessly), plus OPTIONS (Computer Level, Key
  Config, Time Limit, Music/Effect); no speed select exists in
  this port. Empirically: A/B/C are light/medium/heavy kick with
  Start pre-held for punches, crouching variants with Down, and a
  tight QCF+Start+A hadouken was verified in flight. JIT and
  interpreter fight frames are pixel-identical; audio probe shows
  announcer DAC active. Fusion captures match (select world map,
  VS card, fight HUD) — including the truncated top-edge
  PRESS/START text and thick health bars overlapping the names,
  which are faithful to the original. X/Y/Z/Mode in-fight need
  `MD_SIX_BUTTON=1` headlessly (defect 43); the launcher enables
  6-button from settings by default.
- Street Fighter II': Special Champion Edition (verified dump,
  `3cc2927c...`, region U, registered as
  `GameId::StreetFighter2CE`) boots through the SEGA/CAPCOM logos
  and title zoom to the CHAMPION/HYPER speed menu, GAME
  START/V.S./GROUP BATTLE menu and the 12-portrait PLAYER SELECT
  (bosses selectable, verified M.Bison), and the VS screen
  (Ryu vs Blanka) — attract mode plays correctly with announcer
  DAC active and zero illegal instructions. **Known defect:** the
  player fight load derails in both engines (single vector-4 at
  `$40464`; the game's own crash screen shows PC `$00040424`
  data) in every variant tried (fighters, speeds, modes, confirm
  buttons, also in OPTIONS entry at `$30424`), so the first fight
  is unreachable in ours while Fusion loads it normally (Ryu vs
  E.Honda verified). The scene-load dispatcher path
  (`$0093xx-$0099xx`) is implicated; see the investigation report
  in `build/sf2ce_report.md`. Button mapping beyond select-confirm
  (Start confirms menus; A/B/C confirm the fighter) is therefore
  not yet reachable.
- Super Street Fighter II (verified dump, `a409ea5b...`, GM
  T-12056-00 region U, 5 MiB image, registered as
  `GameId::SuperStreetFighter2`) boots after defects 41-42 through
  the entry bank checksums, SEGA/Capcom logos and the Ryu-reach
  title animation to the title logo ("The New Challengers"),
  matching Fusion. **Known defect:** at ~frame 2650 the attract
  demo build derails into ROM data at `$068004` in both engines
  (fault loop; the JIT now logs it rate-limited per defect 44),
  blanking the screen, so the menu/select/fight path is not
  reachable in ours while Fusion proceeds through the
  SUPER TOURNAMENT/VERSUS/GROUP/OPTION menu, select grid, ladder
  and fight (all captured). The dispatcher that consumes the
  banked stream tables is implicated; title/menu data itself
  (banked copies through the `$380000` window) works. Test doubling:
  with the pre-mapper build the game showed only its red checksum
  fail screen, so defects here are layered — see defects 42/44.
- 16 Ton (verified dump, `94cfa6b2...`, GM 00054503-00 region J,
  registered as `GameId::Ton16`) boots through its attract walk and
  "IC CHECK ERROR / BOOTLEG LOAD" probe (now passing with the EEPROM
  model of defect 45) to the `16t` title, help pages (0/5-5/5,
  Down/Up navigate) and controllable Round 1 gameplay (Left/Right
  walk, A/C jump, B attack, Start pause; SCORE/HI-SCORE/ENEMY/SLOTS
  HUD), with zero exceptions and a byte-identical JIT/interpreter
  gameplay frame. Kega Fusion 3.64 captures match, including the
  garbled attract-transition frames around frames 690-900 (faithful)
  and the help/title screens. The hosted build's help pages rolled
  on their own with the default 6-button pad until defect 47
  (TH timeout); headless replay of a hosted session's input movie
  with `MD_SIX_BUTTON=1` now matches Fusion's static pages.
  Cold-boot vs soft-reset bulk EEPROM
  read behaviour and an audio comparison (sparse clicks flagged)
  are not yet validated.
- 16-Bit Rhythm Land (verified dump, `58337203...`, "SAMPLE
  PROGRAM", region JUE, registered as `GameId::RhythmLand`) boots
  after defect 46 through its NOTICE break screen to the title
  (PRESS START BUTTON) exactly as in Kega Fusion 3.64 captures.
  It is a Flemteam 2018 rhythm sample (difficulty/BGM-select menu
  and rhythm stages by design); with the fix the VM no longer
  derails at frame 18. Interactive play past the title and an
  audio comparison (XGM DAC/FM tracks) are not yet validated;
  pre-fix it was a silent black screen with a 1.6M-exception storm.
- 6-Pak (verified dump, `121f7c8b...`, MEGAGAMES 6in1 US,
  GM MK-1717-00, region byte `4`, registered as `GameId::SixPak`)
  boots to its GAME SELECT menu (COLUMNS, SONIC THE HEDGEHOG,
  SUPER HANG-ON, THE REVENGE OF SHINOBI, GOLDEN AXE, STREETS OF
  RAGE; Left/Right cycle, Start confirms) and launches embedded
  games by copying a per-game stub (own SP + entry) to RAM and
  jumping — no soft reset. Sonic reaches Green Hill gameplay and
  Columns (not otherwise in our registry) reaches its first
  controllable board; the other four launch correctly to their
  title/attract screens, with zero exceptions and no JIT churn on
  switch. Fusion captures of the menu, Sonic title/Green Hill and
  Columns title match ours. Sonic's movement was validated
  frame-by-frame after defect 47: with the 6-button TH timeout
  missing (pre-fix builds) Sonic trembled in place at walking
  pace in the hosted build; with the fix his acceleration,
  camera scroll and level timer match the 3-button-pad run
  exactly, headlessly and hosted. One suspect remains: Super Hang-On's
  menu screens garble in ours (also under the interpreter; attract
  race is clean) — since revisited standalone: the Fusion mode menu
  is clean, confirming a VDP defect on those static screens (see the
  Super Hang-On bullet below).
- 688 Attack Sub (verified dump, `21808f8b...`, GM MK-1401-00
  region U, registered as `GameId::AttackSub688`) boots through
  the SEGA logo and title ("PRESS START BUTTON TO BEGIN MISSION
  SELECTION") into Mission Selection (10 missions), the
  Configuration Panel, Radio Room mission orders, Conn and the
  Periscope station (raised to surface view, rotation verified),
  with screen text/gauges rendering cleanly and matching Fusion
  captures of the title and Conn art. Pointer controls are
  1px/frame pulses (A click, directions move); the plotted
  canonical script reaches the raised periscope at ~frame 17,000.
  Ship's Control/Weapons/Sonar/Status hotspots, torpedo launch and
  audio comparison are not yet validated (robustness run to the
  periscope with `MD_EXC=1` was clean).
- 777 Casino (verified dump, `d6a102d9...`, zeroed header except
  entry `$4B6`/SP, registered as `GameId::Casino777`) boots through
  its slot-reel title (1 PLAYER/2 PLAYERS), the story taxi drive
  and protagonist select into the top-down casino town (HOTEL,
  777 casino, BLACK JACK building, NPC tips) and the casino slot
  floor, with clean Chinese glyphs, zero exceptions and no
  JIT/interpreter divergence. Cashier deposit/PIN flow is partially
  mapped (C confirms); actually playing a machine in adventure
  mode (bet/spin interaction) was not achieved by blind input and
  remains open, as does an audio comparison. Fusion captures of
  the title/story/town screens match our rendering.
- Disney's Aladdin (Final Cut) (hacked dump `3b5b0c39...`, internal
  title `ALADDIN-REMIX`, GM MK-1058-00 region U, 4 MiB image,
  registered as `GameId::AladdinFinalCut`) boots through the
  Disney/Virgin logo, title (PRESS START/OPTIONS), the
  annotated-items screen and the story/Jafar cutscenes into
  controllable Level 1 (Agrabah Market; run verified, HUD
  lives/apples correct) with zero exceptions; a single Start press
  at the title suffices (the items screen is timed). A
  JIT/interpreter spot-check at the title is pixel-identical.
  Fusion captures of the logo, title, items screen, story panels,
  level card and gameplay match ours. Later levels and an audio
  comparison are not yet validated; the header checksum mismatch
  is part of the hack dump.
- Alex Kidd in the Enchanted Castle (verified dump, `451a3cde...`,
  GM 00054004-01 region JU, registered as
  `GameId::AlexKiddEnchantedCastle`) boots through the SEGA logo
  and built-up title (PUSH START BUTTON) and START/OPTIONS menu
  into Rookietown Level 1 with controllable on-foot gameplay
  (Right walk — slow by design, ~0.3-0.45 px/frame, no trembling —
  A/C jump, B punch breaking chests for money) and zero
  exceptions. Fusion captures of the title, story/attract text and
  Rookietown match ours. Later stages (including the motorbike
  sections seen in attract) are not yet validated.
- Alien 3 (verified dump, `03912aff...`, GM T-081096 00 region
  JUE, registered as `GameId::Alien3`) boots through the
  SEGA/Arena/Probe/Acclaim logo sequence and static title (no
  prompt until Start opens START/OPTIONS) into Stage 01 gameplay
  (Ripley on the pier: walk/camera scroll, B fire with ammo
  decrement, C jump, A weapon select; timer/radar/energy HUD), with
  zero exceptions and pixel-identical JIT/interpreter frames; the
  attract demo loop also runs cleanly. Two transients match
  Fusion and are faithful: the stage card shows no mission
  objective text, and Ripley's sprite briefly disappears during
  a leap/knockdown sequence after a long Right hold before
  reappearing (timer/radar/CPU all continue; not a softlock).
  Later stages and an audio comparison are not yet validated. The
  analyzer reports one undecodable data word (`$00CDF6`) that no
  sampled run executes.
- Castlevania: Bloodlines (verified dump, `5bfe171f...`, GM
  T-95076-00 region U, registered as
  `GameId::CastlevaniaBloodlines`) boots through the
  license/SEGA/KONAMI logos and the opening cutscene (skippable
  with Start) to the title menu (1P START/PASSWORD/OPTIONS), John
  Morris character select and the Stage 1 Europe map into
  controllable Stage 1-1 gameplay (Right walk with camera scroll;
  A whip, B jump, C subweapon) with zero exceptions and stable
  idle (parallax, flickering torches). The unattended title menu
  times out back to the title after a few hundred frames. Fusion
  captures of the title, menu, select, map and gameplay match
  ours; the near-black level-load transient matches the intro
  pan timing. Later stages, Eric mode and an audio comparison
  are not yet validated.
- Side Pocket (verified dump, `3fae7525...`, GM T-13083-00 region
  JU, registered as `GameId::SidePocket`) boots through the
  SEGA/DATA EAST logos and title into mode select (1P/2P Pocket,
  2P 9-Ball, Trick, Jukebox), the Stage 1 Los Angeles card and
  the first table's aiming phase. Controls verified headlessly:
  Up/Right raise the aim guide, Down and (from above horizontal)
  Left lower it — Right≡Up is genuine game logic, confirmed in
  Fusion; B+direction sets spin presets (LEFT/RIGHT/FOLLOW/DRAW),
  B alone toggles ball numbers, A starts the sweeping MIN…MAX
  power meter and a second A strikes (slowest at the
  +250/+500-frame turning points), C cancels back to aiming. The
  canonical break shot ends identically under JIT and interpreter.
  No battery SRAM is declared in the header. 2P/Trick modes,
  later stages and an audio comparison are not yet validated.
- Disney's Aladdin (original US dump, `a3779fc7...`, GM MK-1058-00
  region U, registered as `GameId::Aladdin`) boots through the
  SEGA/Disney/Virgin logos, title (PRESS START/OPTIONS), the timed
  annotated-items screen and story/Jafar cutscenes into
  controllable Level 1 (Agrabah Market; run verified, HUD lives 3
  / apples 10) with zero exceptions; a single Start press at the
  title suffices. Fusion captures of every scene match ours.
  Distinct from the Final Cut hack entry above (2 MiB, valid
  header checksum). Later levels and an audio comparison are not
  yet validated.
- Caesar's Palace (verified dump, `32bcaeca...`, GM T-70146-00
  region U, registered as `GameId::CaesarsPalace`) was blocked at
  boot by defect 48; with the TAS decoder fix it boots through
  the SEGA/Virgin/Illusions logos and title into the QUICKASHIER
  hand-cursor account screen (direction pulses move the hand,
  B presses; bankroll persistence is by issued password code —
  no battery SRAM is declared), the scrolling casino lobby and a
  playable slot machine ($5 bet placed, lever pulled, reels
  spin), with zero exceptions. Fusion captures of the logos,
  title, QUICKASHIER and lobby match ours. Other casino games
  and password-continuation flows are not yet validated.
- Cal Ripken Jr. Baseball (verified dump, `1a76b129...`, GM
  T-87046-00 region U, registered as
  `GameId::CalRipkenJrBaseball`; header checksum field is zeroed)
  boots through the SEGA/Mindscape logos and Ripken portrait
  title into the main menu, team/opponent/stadium selects and
  lineup, reaching the at-bat view: C pitches, the CPU batter
  swings and puts the ball in play, and fielding resolves to the
  next batter with A+direction input. No battery SRAM is
  declared. The second hit's fielding phase sits in a waiting
  state for the correct fielder input (VDP writes continue; not
  a hang), so Baltimore's batting half (human swing) is not yet
  validated, nor are later innings. Fusion captures match.
- Caliber .50 (verified dump, `f7293443...`, GM T-58026-00
  region J, registered as `GameId::Caliber50`) boots through a
  long story intro (~33 s of text/fades) to the title
  (PRESS START), START/OPTIONS menu and Stage 1 top-down
  soldier run-and-gun gameplay (8-way movement, B rifle fire
  without decrementing the separate HUD counter, camera scroll,
  enemy soldiers returning fire) with zero exceptions. Walk
  speed is slow by design (~0.5 px/frame, monotonic, no
  trembling). Fusion captures match. Later stages and an audio
  comparison are not yet validated.
- California Games (verified dump, `32db399d...`, GM MK-1207-00
  region U, registered as `GameId::CaliforniaGames`) boots
  through the SEGA logo and title into the SELECT menu; both the
  COMPETE IN ALL EVENTS player setup and the shorter
  PRACTICE ONE EVENT route reach playable Half Pipe (Up pumping
  sustains the run, a timed Right+A kick turn scores 200), with
  zero exceptions and a pixel-identical JIT/interpreter practice
  run. The game collapses A/B/Start into one menu bit (C is
  distinct and appears to abandon the event), and three falls
  end the practice run — all faithful. Other events,
  compete-mode completion and an audio comparison are not yet
  validated. No battery SRAM is declared (high scores are
  RAM-only).
- Cannon Fodder (verified dump, `3e583347...`, GM T-070366-50
  region E, registered as `GameId::CannonFodder`) boots through
  the SEGA/licensed-by screens, poppy title and credits loop
  (any button jumps to Boot Hill) into the Boot Hill main menu
  (LOAD/SAVE five-letter passcode system — no SRAM), Mission 1
  briefing and controllable soldiers (d-pad pointer, A orders
  the squad, B crosshair fire; enemy contact verified) with
  zero exceptions and a pixel-identical JIT/interpreter frame.
  As a PAL dump it runs ~20% fast in wall-clock at the NTSC
  presentation rate (existing documented timing approximation;
  per-frame speeds look deliberate). Later missions are not yet
  validated.
- Captain America and the Avengers (verified dump, `8bb44d7e...`,
  GM T-13056-00 region J, internal title `AVENGERS`, registered
  as `GameId::CaptainAmericaAndTheAvengers`) boots through the
  SEGA/DATA EAST/Marvel cards and title menu (1P/2P/Training/
  Option) into four-hero character select (direction-verified),
  timed story pages and Scene 1 street gameplay (walk, B/C
  punch scoring hits — the two buttons are indistinguishable in
  this dump — A jump) with zero exceptions and
  register-identical JIT/interpreter movement. Without Start by
  ~frame 1200 the attract demo auto-plays a different backdrop,
  which is faithful. Later scenes, other heroes and an audio
  comparison are not yet validated.
- Captain Planet and the Planeteers (verified dump,
  `ff6c43f3...`, GM T-95026-00 region U, registered as
  `GameId::CaptainPlanet`) boots through the SEGA logo and
  title (PRESS START) into OPTIONS (skill/button/sound test,
  verified), the timed Planeteer selection screen (~60-minute
  countdown) and the "Verminous Skumm's Sewer Hideout" briefing
  into on-foot sewer gameplay (Right walk with camera scroll,
  A shot with projectile in flight, C jump) with zero
  exceptions. The no-input attract demo bypasses the
  options/selection/briefing path entirely. Later levels and
  SUPER power use are not yet validated.
- V.R. Troopers (verified dump, `071d5c97...`, GM MK-1576-00
  region C, registered as `GameId::VrTroopers`) was blocked at
  the SEGA logo by defect 50; with the self-loop single-step fix
  it boots through the SEGA/Saban/Syrox logos and title
  (PRESS START BUTTON) into the mode menu (STORY GAME/VS
  BATTLE/CPU DUEL/OPTIONS), story briefing and the pier fight
  (Right walk/camera scroll, Up jump, Down crouch, B punch,
  C kick; timer/health HUD) with zero exceptions, matching the
  one-byte diagnostic-patch evidence run. Some static screens
  (Saban/title/story text) show overlapping glyphs in stills in
  ours — compare against Fusion before treating it as a defect.
  Later levels and an audio comparison are not yet validated.
- Warrior of Rome II (verified dump, `d480661c...`, GM
  T-22056-00 region A, header checksum mismatch in the dump,
  registered as `GameId::WarriorOfRome2`) was blocked at init by
  defect 49; with Line-F implemented it boots through library
  init to the title art and Game selection menu (1 Player/Map
  select mode/difficulty/Map selection/Sound test/Load data/
  Start) and the top-down strategic map (cursor movement and
  selection verified) with zero exceptions. Battery SRAM is
  declared (`$F8`, `$200001-$203FFF` byte-odd) and is implemented
  by the existing SRAM path. Later scenarios/battles and an SRAM
  save round-trip past first control are not yet validated.
- Wiz 'n' Liz (verified dump, `d65718df...`, GM T-113026 region
  JUE, registered as `GameId::WizNLiz`) boots through the SEGA
  logo, long story intro and Psygnosis title into Single Player
  Options (SNAP/PASSWORD/LEVEL/SKILL/CREDITS!/PLAY) and
  controllable Level 01 gameplay (Right/Left run with camera
  scroll, B/C tap jump, B/C hold fly) with zero exceptions and a
  pixel-identical JIT/interpreter frame; Start pulses every
  180 frames skip the intro. No battery SRAM is declared
  (password system). The password banner (`PASSWORD` + code +
  `APPRENTICE LEVEL 01`) staying on screen over gameplay and
  `TIME-2:00` never ticking during the sampled play are faithful:
  Fusion shows the identical banner, frozen timer and
  uncollected fruit in the same situations. Later levels are not
  yet validated.
- Wonder Boy VI: Monster World IV (verified dump, `ac84278c...`,
  GM G-5519-01 region UE, header checksum mismatch in the dump,
  registered as `GameId::MonsterWorld4`) boots through the SEGA
  logo and title (PRESS START BUTTON → NEW GAME) into the
  auto-advancing intro (story text, Asha close-up, Estahaan
  Point card) and dialog-gated first control in Sarina
  (Right walk/camera scroll, B sword, C jump) with zero
  exceptions. Battery SRAM is declared (`$F8`,
  `$200001-$2003FF` byte-odd); behaviour before the first save
  point is identical with and without an `.srm`, and no save
  happens before first control, so a save round-trip is not yet
  validated. Towns/dungeons past the opening are not yet
  validated.
- World Cup Soccer (verified dump, `05aa5795...`, GM
  00004009-00 region JU, registered as `GameId::WorldCupSoccer`)
  boots through the SEGA logo and title (WORLD CUP/TEST MATCH)
  into team/member selection (world-map cursor, YES/NO panel,
  4-4-2 member lists), the elimination-league groups and a live
  match (clock running, direction holds move the controlled
  player with camera follow, A is the kick/pass action) with
  zero exceptions. Belgium scores while the player idles, as in
  the sim. No battery SRAM is declared. Later matches/tournament
  completion are not yet validated.
- World Series Baseball '96 (verified dump, `679d4111...`, GM
  MK-1242-00 region F, registered as
  `GameId::WorldSeriesBaseball96`) boots through the
  SEGA/SEGA Sports logos and scrolling title into GAME SELECT
  (game/roster/trade/visitor/home stages), the pre-game pose
  screen and the at-bat view (timed pitches advance the
  ball/strike count with MPH overlays; pause menu verified)
  with zero exceptions and a pixel-identical JIT/interpreter
  at-bat frame. Battery SRAM is declared (`$F8`,
  `$200001-$20FFFF`, 32 KiB `.srm` written once a game begins)
  and persists through the existing SRAM path. As started here
  both sides are CPU-driven at pitch time despite exhaustive
  button sweeps, so human batting (and later innings/season
  play) is not yet validated.
- WWF Super WrestleMania (verified dump, `2d967473...`, GM
  T-081086-00 region JUE, registered as
  `GameId::WwfSuperWrestlemania`) boots through the
  SEGA/copyright/Flying Edge logos and title into mode/match-
  type/difficulty/opponent menus, wrestler select
  (direction-verified) and in-ring announcer intros, reaching a
  full 1P-vs-CPU match (walk/grapple contact, C punch damaging
  with health-bar drops, B kick pose, health bars, winner
  screen on idle) with zero exceptions. Belt-background menu
  text is partially covered by corner sprites in both (faithful
  layering). Player-initiated grapple throws were not achieved
  with A/Right+A mashing. Later events are not yet validated.
- Ys III: Wanderers from Ys (verified dump, `e720dcc1...`, GM
  T-49146-00 region U, registered as `GameId::YsIII`) boots
  through the SEGA logo and temple intro (Start-skippable) into
  the Ys logo splash/slideshow and the New Game Sarina opening
  (dialog advances with B taps; stops freeze at the town dialog)
  to on-foot control (Right/Left walk with camera scroll,
  C jump; no sword animation visible at spawn with any button)
  with zero exceptions. Battery SRAM is declared (`$F8`,
  `$200001-$203FFF` byte-odd) and the game's `NARU4000`
  signature persists in the `.srm`. Dungeons/combat, save slots
  past the signature write and a full save round-trip are not
  yet validated.
- Zool (verified dump, `363cc6a1...`, GM T-83096-00 region U,
  registered as `GameId::Zool`) boots through the SEGA/GAMETEK
  logos and candy title (press start to play / press A for
  options, both verified) into the Level 1-1 get-ready card and
  side-scrolling gameplay (Right run with camera scroll, B jump,
  A shoot with projectile, C aerial spin) with zero exceptions
  and pixel-identical JIT/interpreter frames. The unattended
  attract loops title→intro panels forever. Later levels and an
  audio comparison are not yet validated.
- Zoop (verified dump, `29730cb5...`, GM T-139086-00, region
  byte `4`, registered as `GameId::Zoop`) boots through the
  SEGA/Viacom/Hookstone/PanelComp logos and ZOOP title into the
  main menu (continual/level/OPTIONS, verified), stage/difficulty
  select and the Stage 1 board (cursor movement in all four
  directions, A/B/C shoot-swap with colour transfer, a scored
  group clear) with zero exceptions and pixel-identical
  JIT/interpreter board frames; level mode's Stage 1 board is
  pixel-identical to continual's at matched offsets. Any of
  A/B/C confirms menus and shoots (game-side OR-ing, faithful).
  Later stages and game-over/high-score flows are not yet
  validated. No battery SRAM is declared in the header.
- NHLPA Hockey '93 (verified dump, `524e7e61...`, GM T-50396-00
  region U, registered as `GameId::NhlpaHockey93`) boots through
  the EA logo into the title/menu flow; scripted Start pulses
  (`650/850/1100/1450 :128:12`) reach faceoff and in-match play.
  The EA logo is tiled five times identically in JIT and
  interpreter frames; Kega Fusion 3.64 shows the same five-fold
  logo (faithful). No exceptions observed; later periods and
  an audio comparison are not yet validated.
- Ninja Burai Densetsu (verified dump, `212c70be...`, GM
  G-4524-00, region blank/JP, registered as
  `GameId::NinjaBuraiDensetsu`) is a turn-based tactics game:
  Start at the portrait title reveals the New Game/Continue
  menu, story pages advance with Start (page 1) and A (page 2),
  and Stage 1 is the tactics map itself (entered ~frame 6600).
  D-pad moves the cursor/camera, C opens the confirm/cancel
  prompt and C again moves the soldier (verified to the next
  unit's turn). The header declares serial EEPROM (`$E8` at
  `$200001`, the implemented microwire path); no save write was
  observed in the segment reached. Side-scrolling special
  stages (triggered by landing on special spaces) are not yet
  validated. JIT and interpreter menu frames are pixel-identical,
  and Fusion captures of the title/story/map match.
- Populous II: Two Tribes (verified dump, `f0692376...`, GM
  T-70316-50 region E, registered as `GameId::Populous2`) boots
  through the EA logo and title (`PRESS START`) into the name/
  world flow; the script `780:2:10,810:64:10,900:1:10,950:64:10`
  reaches the world map with cursor and power selection
  verified. As a PAL dump it runs ~20% fast in wall-clock at
  the NTSC presentation rate (documented timing approximation).
  Kega Fusion 3.64 on a US console refuses this PAL dump with
  its "CARTRIDGE INCOMPATIBLE WITH THIS SYSTEM" screen, so no
  Fusion gameplay capture exists; ours boots it through the
  PAL version register. Later worlds are not yet validated.
- Power Monger (verified dump, `ca348fe6...`, GM T-50426-00
  region UE, registered as `GameId::PowerMonger`) boots through
  the EA logo and title into name entry, the welcome menu, the
  continent world map (cursor movement verified) and the
  isometric land view (Start pauses). The JIT name-entry tile
  bug is defect 53. Fusion renders the title and name-entry
  backgrounds cleanly and shows the red cursor box on the
  letter grid; ours garbles the artwork around the window box
  (title black bands, repeating edge tiles on name/land
  screens) identically in JIT and interpreter, and the
  name-entry cursor sprite — correct in VRAM — is never drawn.
  Pattern DMA contents were verified byte-exact against the
  ROM, so the divergence is in nametable upload/fetch
  sequencing (open issue; the continent map and land centre
  render cleanly). Land-view hero/icon control beyond the
  tested button sequences is not yet validated.
- RBI Baseball 3 (verified dump, `fb443f7c...`, GM T-48096-00
  region UJE, header word order "RBI 3 Baseball" with a zeroed
  checksum field, registered as `GameId::RbiBaseball3`) boots
  through the TENGEN/RBI/MLB/credits sequence into the title
  menu (`1P PLAY` default) and team/pitcher/lineup selects
  (A confirms, direction moves the cursor; short A pulses at
  560/700/800/1000/1150 frames), the Top 1 scoreboard (any
  button dismisses it) and the at-bat view. The CPU pitcher
  delivers by waiting; A is the swing button (contact was not
  achieved on the sampled first pitches), and in Bottom 1 the
  human pitcher throws with plain A, the ball resolving to the
  next batter. Zero exceptions; JIT and interpreter at-bat
  frames are byte-identical, and the Fusion at-bat capture
  (Finley vs Finley, Top 1) matches. Later innings/fielding
  beyond the first resolution are not yet validated.
- Spider-Man and Venom: Maximum Carnage (verified dump,
  `7fa9b455...`, GM T-081256-00 region JUE, registered as
  `GameId::MaximumCarnage`) boots through its long ROM-checksum
  loop (black until ~frame 250, faithful), SEGA/LJN/GREEN JELLY
  logos and the unskippable title build to the START GAME
  screen (~frame 7200). Start HELD (`7000:128:1000`) triggers
  the story; short Start pulses every 300 frames skip it to the
  NEW YORK STREET card, with Spider-Man spawned at ~frame 9600
  (JIT/interpreter pixel-identical). Right walks with camera
  scroll, A is the damaging punch (score 000020 against "BILLY"
  verified), B jumps, and Up+Right+B performs a web-swing-like
  traversal; the C-button role and Start/helper call are
  unresolved, and the hero-select screen is passed inside the
  story-skip pulse window (not captured). Six-button pad mode
  breaks the verified title script — use the default 3-button
  pad for this ROM. No header SRAM is declared. Fusion captures
  of the story panel and the spawn HUD match.
- MLBPA Sports Talk Baseball (verified dump, `553eb977...`,
  MK 00001211-00 region U, registered as
  `GameId::SportsTalkBaseball`) boots through the SEGA logo and
  MLBPA licence text into the title menu, where Start (not A)
  confirms. C confirms the later selects; in team select the
  highlight must be moved into the team names with Down before
  C locks a team, and choosing the same club for the CPU is
  rejected (a different CPU team must be highlighted). The
  documented script reaches in-game at-bat (Walker/Grace,
  "BALL/STRIKE .. MPH" calls) by ~frame 12200 with zero
  exceptions; Fusion captures of the selects and at-bat view
  match. The header declares serial EEPROM (`$E8`, port
  `$030D41` — the implemented microwire path); CONTINUE
  persistence was not tested.
- Super Thunder Blade (verified dump, `c5d33c2e...`, GM
  00004003-00, registered as `GameId::SuperThunderBlade`) boots
  through the SEGA logo and title art; the first Start only
  reveals the START/OPTIONS menu and a second Start launches.
  After the hangar intro, Stage 1 flight begins ~frame 1750:
  Left/Right steer helicopter and camera, Up/Down move between
  the near/far extremes, and A/C fire identically (B shows no
  visible fire effect). The scripted first segment ends frozen
  at the TAKE OFF prompt, which a Down hold resumes — intended
  game flow in both engines. A checkerboard overlay is visible
  for ~100 frames at flight entry in both engines, while
  Fusion's flight-entry frame is clean — a transient
  upload/fetch artifact (open minor issue). No exceptions;
  analysis is COMPLETE.
- Sylvester & Tweety in Cagey Capers (verified dump,
  `8eec8b4a...`, GM T-048346-00 region UEJ, registered as
  `GameId::SylvesterAndTweetyInCageyCapers`) boots through the
  publisher logos into the title; a single Start
  (`1800:128:15`) reaches Level 1 (bedroom). Right walks, C
  jumps and B pounces (all verified); repeated Start during
  gameplay has a pause/skip side effect. Fusion captures of
  the title and Level 1 match. Later levels are not yet
  validated.
- ToeJam & Earl II: Panic on Funkotron (verified dump,
  `4e75cc18...`, GM MK-1043-00 region U, registered as
  `GameId::ToeJamAndEarl2`) boots through the SEGA logo and
  title story sequence (Start pulses skip the story; A/C do
  not) into Level 1 Funky Forest. Player 1 is Earl and Player 2
  is ToeJam on a shared screen (both ports verified
  independently); C jumps, B throws jars and Up interacts (the
  fountain tip must be read with Up before the pair can pass).
  Static analysis reports one undecodable word at `$00F0CA`
  (data on the tested path; no runtime effect observed). No
  SRAM is declared. Fusion captures of the title/story/Level 1
  match. Later levels are not yet validated.
- Toy Story (verified dump, `6f6557ad...`, GM T-239046-00,
  registered as `GameId::ToyStory`) boots through the Disney/
  Pixar logos into Level 1: Start pulses at 2450/2600 plus A
  taps every 200 frames from 3300 advance the story, Right
  walks, A and C both jump (byte-identical frames) and B is the
  whip. The 4 MiB image fits the cartridge window directly (no
  bankswitching). The Psygnosis chrome lettering renders
  slice-displaced on a static screen identically in JIT and
  interpreter, while Fusion renders it cleanly (open issue,
  same family as the Power Monger background garble). Level 1
  gameplay matches Fusion. Later levels are not yet validated.
- Uncharted Waters: New Horizons (verified dump,
  `5c1d7270...`, GM T-76126-00 region U, registered as
  `GameId::UnchartedWatersNewHorizons`) was blocked at boot by
  defect 52; with the Z80-edge fix it boots stock through the
  SEGA/KOEI logos to the title. Start opens NEW GAME/CONTINUE
  (C confirms; A confirms nothing), C confirms Joao at
  character select, the name-change prompt is skipped with
  Right (thumbs-down) + C, intro dialog advances with periodic
  C taps, and Lisbon town control is reached (~frame 12000):
  Right/Down movement with camera scroll, Start system menu
  (Save/Load/Map/Port/End game) and B status window verified.
  Battery SRAM is declared (`$F8`, `$200001-$20FFFF` byte-odd,
  32 KiB `.srm`); the save → continue round-trip passes stock
  (save written at the confirm; CONTINUE restores Lisbon at
  9:30AM exactly).
  Fusion captures match the logos/title/menu/character-select
  screens (its dialog C pulses were missed by automation and
  fell through to attract captain cards, so town control is
  stock-verified headlessly). Sailing/business gameplay past
  the town is not yet validated.
- X-Men 2: Clone Wars (verified dump, `30bb09be...`, GM
  MK-1550-00 region JEU, registered as `GameId::XMen2CloneWars`)
  was blocked at boot by defect 51; with the scale fix it boots
  through the attract cycle (Beast snow demo → Cerebro SEGA
  logo → MARVEL logo → copyright → title ~frame 2800) and a
  Start press on the title (`2850:128:1`) reaches Mission 1
  (Gambit in the snow, no hero-select on this path). Right/Left
  walk, B is the staff attack, C jumps, Down crouches and Start
  pauses; the A mutant power was not confirmed in the sampled
  contexts. The bottom-right PRESS START prompt remains during
  the mission (Player-2 join). JIT and interpreter agree, and
  Fusion captures of the attract demo, title and Mission 1
  match.
- X-Men (verified dump, `49f601ab...`, GM MK-1057-00 region U,
  registered as `GameId::XMen`) boots through the looping
  title reel (logo, key art, Danger Room, story scroll,
  attract demo). The scripted path (Start at 400 — a press at
  the f600 wipe frame is dead — difficulty confirm at 1900,
  hero confirm at 2200, P1 lock-in at 2900, P2 Start at
  3500/4200) reaches the Savage Land branch: Right walks with
  camera scroll, B is the staff attack, C jumps and A fires
  the mutant power (pink charged card). Start (not A/B/C or
  Right+A) confirms hero select, matching the on-screen
  prompt; after P1 lock-in the room waits for Player 2 with no
  timeout (a 1P-only skip was not found). The four heroes are
  Gambit/Nightcrawler/Wolverine/Cyclops (no Storm in this
  dump). The later reset-button requirement was not seen in
  the segment reached. Zero exceptions; JIT and interpreter
  agree at the sampled frames. Fusion captures match through
  hero select/bio/waiting room (automation did not deliver the
  Player-2 Start key, so the mission segment itself is
  headless-verified only).
- RBI Baseball '95 (dump `89f8114f...`) is a genuine SEGA 32X
  ROM (header system string `SEGA 32X` at `$100`, the only such
  string in the image) and is **unsupported** by the Genesis
  pipeline: the stock boot fails its `MARS` mailbox check at
  `$A130EC` and jumps to `$00881084`, which the JIT correctly
  rejects as outside ROM/work RAM, then loops on vector 4. No
  SH2 opcode ever executes. It is deliberately not registered
  with a Genesis `GameId`.
- Vixen 357 (dump `01deaffd...`, GM T-25133-00 region J) —
  **known issue, not registered**: boot, SEGA/MASAYA logos,
  opening attract and the title menu are verified headlessly
  (Start pulses every 120 frames draw in the Beginning/Continue
  menu ~frame 1550; Down moves the cursor, A/C confirm
  Beginning, Continue shows four No Data slots; the declared
  battery SRAM `$F8` `$200001-$203FFF` is never written in the
  segment reached). After Beginning, the diamond-wipe
  transition and programme reloads loop the opening attract
  indefinitely (verified to 30,000 frames, JIT and interpreter
  identical, compiled-block count frozen at 611) instead of
  reaching the stage-description screen and Scene 1 tactical
  map. Fusion proceeds from Beginning through the backstory
  text pages and stage-description art, confirming the
  divergence is ours, in the Masaya library scene stack around
  the post-Beginning programme reload (Z80 handshake/timing or
  VDP-status polling suspects). It stays unregistered until
  that divergence is found.
- Aerobiz Supersonic (verified dump, `d1d12c86...`, GM
  T-76136-00 region U, registered as `GameId::AerobizSupersonic`)
  boots through the SEGA/KOEI/Executive Series intro (skippable
  with Start pulses every 300 frames) to the title at ~frame
  7200. The setup chain — NEW GAME → scenario → skill → players
  → region → home-city select (held D-pad flies the plane cursor
  between city dots) → company summary → world map/CEO briefing
  — reaches the APR. 1955 management toolbar screen (Right moves
  the plane cursor between icons, held C opens the route
  planner). C confirms at every prompt; A/B are inert in menus.
  Battery SRAM is declared (`$F8`, `$200001-$203FFF`) but was
  never written in the segment reached (no `.srm` created). Zero
  exceptions; the interpreter diverges only in turn-bar timing
  through the frame-polled setup script. Later seasons/management
  depth are not yet validated.
- Art of Fighting (verified dump, `5d2b45c3...`, GM MK-1146-00
  region U, registered as `GameId::ArtOfFighting`) boots through
  the SEGA/intro loop to the title; Start opens the menu
  (1 PLAYER → PLAYER SELECT, where A/B/C confirm and Right
  selects Robert; Start does not confirm there). The first
  fight (shrine stage vs CPU) is controllable: walk with camera
  scroll, Up jump, Down crouch, A punch, B high kick and C
  special verified. Fighters were initially invisible due to
  defect 55 (fixed); the player-select portraits still render
  sliced into vertical strips in ours (open issue). Zero
  exceptions; JIT and interpreter are pixel-identical at the
  fight frame. Later opponents are not yet validated.
- Crue Ball (verified dump, `967084a5...`, GM T-50386-XX region
  U, registered as `GameId::CrueBall`) boots through the EA logo
  and title menu (Start confirms; A/B/C do not) into the first
  table's bottom view. A held at least ~150 frames launches the
  ball into the playfield (camera travels the table regions,
  score accumulates); any D-pad direction actuates the left
  flipper and C the right flipper (both proven by
  trajectory/score divergence), B tilts (screen shake) and Start
  pauses. No exceptions; JIT and interpreter are pixel-identical
  at the sampled launch frame (deterministic physics in this
  build). The ball sprite itself was not resolved in stills.
- Jelly Boy (verified dump, `978419ea...`, GM 00000000-00 region
  JUE, header checksum field zeroed, registered as
  `GameId::JellyBoy`) boots through the SEGA/EA/Ocean/Probe logo
  chain to the PRESS START title (~frame 1500). Start opens the
  menu (which auto-times-out); B is the only confirm button and
  reaches the TOY DOOR map, where Down (even 10 frames) enters
  Level 1. Controls verified: Right/Left walk with scroll,
  B jumps, Up shifts the camera in-level; A/C showed no attack
  effect at spawn (held A inhibits walking). Zero exceptions;
  JIT and interpreter frames are pixel-identical. No SRAM.
- Math Blaster: Episode One (verified dump, `dab2cf63...`, AI
  T-152016-00 region U, registered as
  `GameId::MathBlasterEpisode1`) boots through the SEGA and
  Davidson logos; the untended intro never reaches the menu
  (still in the cockpit mission briefing at frame 7200), but
  Start at the title opens the options menu. A/B/C cycle rows
  (Start anywhere starts the game). The first activity, Trash
  Zapper Stage One, is fully controllable: D-pad aims the
  crosshair, B (Fire, default preset) registers CORRECT (+200)
  and TRY AGAIN answers, C (Shields) toggles its indicator
  lights and A (Thrust) is inert in this activity. One intentional
  early TRAP #15 (vector 47) was logged with no derail. JIT and
  interpreter frames are pixel-identical.
- Pacific Theater of Operations (verified dump, `83dcc7fe...`,
  GM T-76056-00 region U, registered as
  `GameId::PacificTheaterOfOperations`) boots through the long
  unskippable KOEI cinematic (~frame 12500) to the title. The
  setup chain (Start menu → scenario 1–9 → players/forces/
  wait-time/Y-N/difficulty prompts → briefing pages → budget
  distribution → 20 commander ability sets) is fully navigable
  (C confirms, Left/C = Y, Right/B = N, Left = budget +1) and
  reaches the `Select goal` Pacific map with a D-pad-controlled
  cursor verified. Confirming a goal to enter the turn-1 command
  phase was not achieved with the tried sequences (top box stays
  `1:Hawaii`). Battery SRAM is declared (`$F8`,
  `$200001-$20FFFF`) but never written in the segment reached.
  Zero exceptions; JIT and interpreter menu frames match.
- Rent A Hero (verified dump, `e537f718...`, GM 55508-00 region
  J, registered as `GameId::RentAHero`) boots through the SEGA
  logo/copyright to the title menu (C confirms START; the title
  times out to an attract town demo). Name entry accepts C-typed
  characters and Start confirms/skips with an empty name; the
  story page auto-advances and party dialog advances only with C
  (A/B/Start inert). First on-foot control is the house-party
  interior (all directions walk with camera scroll); C opens the
  field menu (talk/items/status/examine) and talking to the
  father sets the greet-everyone objective. Outdoor town was not
  reached. Battery SRAM is declared (`$F8`, `$200000-$203FFF`)
  but never written in the segment reached. Zero exceptions; JIT
  and interpreter are pixel-identical at the control frame.
- Nakajima Satoru F1 Grand Prix (verified dump, `025d1157...`,
  GM T-72013-00 region J, registered as
  `GameId::NakajimaSatoruF1GrandPrix`) was blocked at boot by
  defect 54 (derailed at frame 19 into the ROM header on a black
  screen, both engines). With the USP/SSP fix it boots stock
  through the intro to name entry (cursor defaults on END; C or
  A commits, typed names behave identically) to the Japanese
  menu (Setting/Test Run/Option/Run). Both Test Run and Run
  (A or C tap; B and Start never confirm) enter the same
  player-controlled race directly; the SETTING screen's EXIT
  returns to the menu and does not start a race. The in-ROM
  OPTION screen (default CONTROL "A": Up/Down shift, Left/Right
  handle, **A accelerator, B brake**, C unused; MISSION
  AUTOMATIC, PIT AUTO) documents the controls. Player control
  is verified headlessly: with A held, a fresh Up tap after the
  start lights go out (edge-triggered; a held Up is ignored,
  which made the car rev in neutral at 000 km/h under hold-only
  tests) launches the car — 248 km/h in 4th gear 200 frames
  after the tap, 298 km/h in 5th, the AUTOMATIC gearbox shifting
  itself, B braking to a stop against a coasting control (000
  vs 139 km/h at matched frame), and Left/Right rotating the
  car. JIT and interpreter are pixel-identical at the race
  frame, with no fault exceptions (only the game's normal
  TRAP #0 scheduler). No SRAM is declared.
- Nakajima S.K. F1 Super License (verified dump, `d7d21b3e...`,
  GM T-72033-00 region J, registered as
  `GameId::NakajimaF1SuperLicense`) shares the defect-54 family:
  stock play now reaches the title/club/SETTING menus (EXIT
  confirm advances to the mode menu where defect 54 looped it
  back), the OPTIONS screen and Test Run round 1 (South Africa
  GP / Kyalami) race screens with the lap timer running. The
  earlier note here had the OPTIONS mapping swapped and called
  race input inert; both are corrected by the batch 9
  revalidation: CONTROL TYPE 1 labels A `[BRAKE]`, B
  `[ACCELERATOR]` and C `[OVER TAKE]`, and live control is
  verified with the sibling's launch technique (script
  `drive_input.txt`): holding B from f5200 and a fresh Up shift
  tap at f5500 launches the car from neutral (gear 0->1),
  Left/Right steer (38,022 px diff at f5800), and A brakes
  (19,652 px diff at f5950 vs the drive run). C (over-take)
  produced 0 px in this solo Test Run window with no opponents,
  not treated as a defect. Revalidation: analysis COMPLETE
  (0 unsupported), recompile 505 blocks, blockdiff frame 5950
  identical JIT/interpreter, YM2612 active on channels 1-6,
  zero exceptions/glitches. Battery
  SRAM is declared (`$F8`, `$200001-$203FFF`); an 8 KiB `.srm` is
  created at init (`APRINET` signature) but no gameplay save
  round-trip was reached.
- Bill Walsh College Football 96 (dump `b90e9d7e...`, GM
  T-50606-00 region UEJ, header checksum mismatch in the dump) —
  **known issue, not registered**: boot, logos, scrolling-credit
  title, setup menu, both-port team select, pre-game menu and the
  Receive/Defend kickoff choice are all verified headlessly
  (Start confirms menus, C confirms Receive/Defend; both teams
  must be selected). Confirming Defend then stalls the gameplay
  load on a frozen black screen (PC `$011A3A` polling VDP status
  bit 1 inside the `$017C06` DMA descriptor flush; field VRAM
  loads but CRAM stays zero, so kickoff/play never starts), in
  both engines pixel-identically with zero exceptions; the
  no-team-selected branch instead freezes on static noise.
  Battery SRAM is declared (`$F8`); an 8 KiB `.srm` is created
  (one nonzero byte) but no save round-trip is reachable. The
  Fusion automation missed the menu polls in this batch, so the
  hardware verdict on the load stall is still pending.
- A Ressha de Gyoukou MD (verified dump, `21295912...`, GM
  G-4532-00 region J, registered as `GameId::AResshaDeGyoukouMD`)
  boots through the SEGA/title attract loop to the START/OPTIONS
  menu (Start confirms; A/B/C dead there), difficulty select
  (Down moves; A/B/C/Start all confirm) and the frozen
  `ゲームを始めます` screen (any button dismisses). The management
  map is controllable: D-pad sets the compass direction, A acts
  in that direction (marker movement north/south proven), and
  Start opens blank blue info windows that pause the sim (cursor
  moves inside; any button closes). Battery SRAM is declared
  (`$F8`, `$200001-$20FFFF`, 32 KiB) but was never written in the
  segment reached (no `.srm` created). Zero exceptions; the
  interpreter differs only in HUD clock phase at matched frames.
  Fusion captures of the management map match.
- Castle of Illusion (verified dump, `2d535ff7...`, Gk
  00001015-00 region US, registered as `GameId::CastleOfIllusion`)
  boots through the SEGA logo, story pages and title; only Start
  confirms at the title (A/B/C inert) into the options screen
  (DIFFICULTY / SOUND TEST / CONTROL `A-SHOT`, `B-SHOT`,
  `C-JUMP·ATTACK`; C cycles values, Start exits). Level 1
  (Enchanted Forest) is controllable: Right/Left walk with
  scroll, C jumps, and throwing an apple with A or B (identical)
  kills a mushroom enemy (+200); no bounce-on-enemy kill was
  observed (side contact damages Mickey, death decrements TRIES
  and respawns). Start pauses in gameplay. Zero exceptions; JIT
  and interpreter are pixel-identical at gameplay and throw
  frames. Fusion captures of the story pages match (its menu
  polls were missed by automation, so Level 1 is headless-verified).
  No SRAM.
- Dragon's Revenge (verified dump, `0953ac06...`, GM T-048266-00
  region JUE, registered as `GameId::DragonsRevenge`) boots
  through the TENGEN logo/artwork wipe to the title; Start opens
  the player-count menu (Down wraps; any button confirms) and
  OPTIONS (DONE/PASSWORD/CHANGE CONTROLS/MUSIC/SOUND/HIGH
  SCORES, whose diagram labels D-pad = left flipper, B/C cluster
  = right flipper, A = tilt). Table play verified: B held
  ≥60 frames launches the plunger ball into play (≤30-frame
  holds fall back; 120 frames launches stronger), the camera
  follows the ball across table regions with scoring, any D-pad
  direction actuates the left flipper, A≡C actuates the right
  flipper in play (empirically indistinguishable despite the
  diagram), B actuates both flippers plus the plunger, sustained
  A/C holding produces a tilt-like palette inversion, and Start
  pauses with a password. Zero exceptions; JIT and interpreter
  are pixel-identical at the table frame. Fusion's title art
  matches (its menu polls were missed by automation). No SRAM
  (passwords).
- From TV Animation Slam Dunk (verified dump, `c8ab7bdf...`,
  T-133037-00 region `"1"`, registered as `GameId::SlamDunk`)
  was halted at boot by defect 56; with the Japan-version fix it
  boots stock through SEGA/logo/intro to the title. Start opens
  the main menu (any button confirms Exhibition there), A
  confirms through team select/starting-five/pre-match screens
  (Shohoku vs Ryonan), and only Start starts the match from the
  VS screen. Live play is controllable: D-pad moves the 1P
  player, A jumps, B passes (C shoots per the in-game key config;
  no shot was positively triggered at centre court, and Type A
  has no dedicated steal). Story-mode Continue is a password
  screen. Zero exceptions; JIT and interpreter both play sanely
  with timing/state divergence at matched frames. Fusion stock
  halts on the same NTSC-only splash (validating defect 56's
  mechanism); live play here is headless-verified. No SRAM.
- Nakajima S.K. F1 Hero MD (verified dump, `9918ce00...`, GM
  T-72023-00 region J, header checksum mismatch in the dump,
  registered as `GameId::NakajimaF1Hero`) boots through the
  title to MODE SELECT (Start confirms; C confirms modes) →
  NAME entry (A commits letters, 9th A exits) → TEAM SELECT →
  WEATHER → SETTING (Up wraps TIRE→EXIT, A confirms EXIT) into
  a player-controlled race. Type A controls are verified live:
  A accelerates (speedometer/gear progression with automatic
  1→2 shift), B brakes (stop vs coast), Left/Right steer; the
  documented manual shift (Up/Down) showed no effect in tried
  variants (taps and holds) and is not claimed. The OPTIONS
  screen documents five control types (A default: A accel,
  B brake, Up/Down shift). Menu polls are infrequent — repeated
  taps are required. Central retest found VRAM/RAM/framebuffer
  byte-identical between JIT and interpreter under the canonical
  script (both land on the same dotted setting/transition screen
  at race-entry frames), so no JIT-specific renderer defect is
  evidenced; race visuals were verified in the interpreter
  investigation runs and in a Fusion capture of the pseudo-3D
  race view. Batch 9 revalidation on the same SHA-256 confirms
  analysis COMPLETE (0 unsupported), recompile 930 blocks, live
  accelerate (0->269 km/h) / brake (230->25) / steer (Left-vs-Right
  8,266 px) control, audio active, zero exceptions, and a
  0-pixel JIT/interpreter diff at race frame 3000. No SRAM is
  declared.
- Mega-Lo-Mania (dump `d95a4a99...`, GM T-68053-00 region J) — **known
  issue, not registered**: static analysis is COMPLETE (0 unsupported),
  and defect 58 fixed its first boot stall (VBlank flag poll), but the
  game still never reaches its intro in ours: VRAM uploads land, CRAM
  stays zero, framebuffer stays black, and the main loop spins in its
  upload-flag chain (`$FF28E6`/`$FF3C00`, DMA at `$001FA0` issued with
  reg1=$64) indefinitely — identically in JIT and interpreter, zero
  exceptions. Kega Fusion shows the intro story screen within ~20 s
  (captured), so the remaining divergence is in the game's
  upload/flag sequencing (possibly the reg1 DMA-enable gate interaction
  at `$8164|$FF00B2`), not instruction decoding. It stays unregistered
  until the intro/title is reached.
- Jurassic Park (verified dump, `b3596cd1...`, GM MK-1056-00 region U,
  registered as `GameId::JurassicPark`) boots through the title and
  island map into first-stage jungle gameplay (Grant + Triceratops
  encounter) with the clean 5-Start entry script (further Start pulses
  pause), Right verified by paired screenshots, zero exceptions; the
  Fusion title capture matches ours. Jump/attack were not isolated
  (the spawn encounter dominates early poses); later stages are not
  yet validated.
- Jurassic Park: Rampage Edition (verified dump, `7adcd0a5...`,
  GM MK-1557-00 region UJE, registered as
  `GameId::JurassicParkRampageEdition`) boots through title/menu/map
  into Level 1 Aviary gameplay (Start pulses at 600/1400/2200; extra
  Start pauses), Right verified with camera scroll, zero exceptions;
  the Fusion title capture matches ours. Jump/fire were not verified
  in the opening climb/nest segment (they appear disabled there);
  later levels are not yet validated.
- Jurassic Park 2: The Lost World (verified dump, `9dc5c6de...`,
  4 MiB, GM MK-1846-00 region F, registered as
  `GameId::JurassicPark2TheLostWorld`) boots through logo/attract to
  the main menu and top-down helipad first stage (Start at
  2600/3000, then Right), D-pad verified with camera scroll, zero
  exceptions; the Fusion logo capture matches ours. Static analysis
  reports INCOMPLETE with 6 undecodable data sites at high ROM
  addresses (never executed). Later levels are not yet validated.
- Paddle Fighter (verified dump, `b2f5ea0d...`, GM 00054503-00 region
  J, header name "SEGANET GAME", registered as
  `GameId::PaddleFighter`) boots through title/rules/opponent profile
  into a Rank 1 match vs U-MAZLER (6 Start pulses to 2600; do not pulse
  Start in match, it pauses), Left/Right paddle control verified by
  paired screenshots, zero exceptions; the Fusion title capture
  matches ours (Japanese title/SELECT screen). A/B/C force actions and
  a full match conclusion are not yet validated.
- Normy's Beach Babe-O-Rama (verified dump, `e48c8d89...`,
  GM T-50786-00 region UEJ, registered as
  `GameId::NormysBeachBabeORama`) was blocked in the JIT by defect 57;
  with the NOT flags fix it boots through the dense-pulse title entry
  (800–1200f window) into the first level's surf-in intro and unpaused
  gameplay (Normy on screen, HUD icon correct), zero exceptions; the
  Fusion title capture matches ours. The interpreter agreed throughout
  via diffboot/blockdiff localization of defect 57. Later levels are
  not yet validated.
- Michael Jackson's Moonwalker (verified dump, `1f09b105...`,
  GM 00004028-00 region JUE, registered as
  `GameId::MichaelJacksonsMoonwalker`) boots through title/mode menu
  into Round 1-1 Club 30 with Start(600)+Start(1000), movement and
  A/B/C punch/kick/jump verified and an enemy defeated (score 100),
  zero exceptions; a Fusion gameplay capture at the equivalent idle
  moment shows MJ present next to the enemy. **Known glitch:** in ours
  MJ's sprite intermittently vanishes while an enemy is in melee range
  (health keeps depleting, death/respawn work; present again in later
  frames) — a sprite-rendering/contact issue to revisit, not a freeze.
  Later rounds are not yet validated.
- OutRun 2019 (verified dump, `993908ec...`, GM MK-1118-00 region U,
  registered as `GameId::OutRun2019`) boots through title/stage select
  into Stage 1 racing (B held accelerates — A/C do not; steering
  verified), zero exceptions; static analysis is INCOMPLETE only for
  one undecodable data word never executed. The attract HUD's
  overlapping speed digits are also present in the Fusion attract
  capture (faithful game quirk, not a rendering defect). Later stages
  are not yet validated.
- Mighty Morphin Power Rangers (verified dump, `c5999af3...`,
  GM MK-1570-00 region U, registered as
  `GameId::MightyMorphinPowerRangers`) boots through title/mode menu/
  story/player select (Right changes Red to Yellow Ranger, Start
  confirms) into a controllable first fight vs Minotaur with movement
  and attack poses verified, zero exceptions; the Fusion attract-fight
  capture (Yellow vs Minotaur) matches ours. Per-button attack mapping
  was not isolated; later fights are not yet validated.
- Psycho Pinball (verified dump, `af29e0e1...`, GM T-120086-50 region
  JUE, header checksum mismatch in the dump, registered as
  `GameId::PsychoPinball`) boots through language/menu/table select
  (staged input sequence in the validation notes) into Wild West table
  play: Down plunger launches, Left/C flippers verified, score/bonus
  advancing, zero exceptions; the Fusion language-select capture
  matches ours. Later tables are not yet validated.
- The Punisher (verified dump, `4b84bd9e...`, GM T-12026-00 region U,
  registered as `GameId::ThePunisher`) boots through the intro story
  into Stage 1 bar combat (Start pulses through 3000 are essential;
  later Start pauses), Left/Right movement in grapple verified, zero
  exceptions; the Fusion intro capture matches ours. Specific
  attack-button mapping was not isolated; later stages are not yet
  validated.
- Samurai Shodown (verified dump, `e57fbd0d...`, GM T-103066-00
  region U, registered as `GameId::SamuraiShodown`) boots through the
  long title sequence (~7200f) into a first fight (Haohmaru vs Jubei)
  with repeated Start entry pulses, movement/attacks verified by
  state divergence, zero exceptions; the Fusion title capture matches
  ours. The minimal essential Start press was not isolated; later
  opponents are not yet validated.
- Shadow Dancer (verified dump, `84f30a72...`, GM 00001114-00 region
  JUE, registered as `GameId::ShadowDancer`) boots through the
  Portuguese intro/story and title into Stage 1 (a long Start hold is
  required to open the menu; short pulses do not advance it), Right/
  C-jump/B-attack verified with score progression, zero exceptions;
  the Fusion intro capture (Portuguese text) matches ours. Later
  stages are not yet validated.
- Stormlord (verified dump, `7d13314d...`, GM T-56026-00 region U,
  registered as `GameId::Stormlord`) boots through title into level 1
  (Start pulses to 1800 only — later Start pauses), Right+A jump
  clears the skull obstacle, zero exceptions; the Fusion title/menu
  capture matches ours. B/C showed no effect at spawn; later levels
  are not yet validated.
- Super Hang-On (verified dump, `9a89a5ad...`, GM 00004011-00 region
  JUE, registered as `GameId::SuperHangOn`) boots through mode/class/
  music select into Stage 1 (Africa) racing (B accelerates, steering
  verified; the stage times out under open-loop input), zero
  exceptions. **Known glitch (same one noted under 6-Pak):** the
  static menu screens (mode/class/music select) show horizontal
  multicolour noise slivers through the logo/headers in ours while
  attract/race/HUD render cleanly; a Fusion capture of the mode menu
  is clean, confirming a VDP tile/upload defect on those screens
  (attract/race unaffected). Later stages are not yet validated.
- Tetris (verified dump, `87801f64...`, GM 00004007-00 region JU,
  registered as `GameId::Tetris`) boots through title/select/settings
  (Start pulses at 240/300/360, spaced 60f) into a live 1P board;
  Left/Right/A/B/C effects isolated by paired screenshots (C is hard
  drop), game still playing at 12000f, zero exceptions; the Fusion
  title capture matches ours. Static analysis reports one undecodable
  data word never executed. Full-game completion is not yet validated.
- Thomas the Tank Engine & Friends (verified dump, `b4fc212c...`,
  GM T-100036-00 region U, header checksum mismatch in the dump,
  registered as `GameId::ThomasTheTankEngineAndFriends`) boots through
  title/name-entry (typed name + EXIT required)/skill/mode screens
  into the first GAME activity with Down driving Thomas along the
  track (verified against a no-input baseline), zero exceptions; the
  Fusion title capture matches ours. The delivery mission itself and
  later activities are not yet validated.
- Thunder Pro Wrestling Retsuden (verified dump, `026d7ddf...`,
  GM T-43013-00 region J, header checksum mismatch in the dump,
  registered as `GameId::ThunderProWrestlingRetsuden`) boots through
  logo/mode/wrestler selects into a live Round 01 match that concludes
  to the CONTINUE screen, menu controls verified, zero exceptions; the
  Fusion logo/title capture matches ours. Static analysis reports one
  undecodable data word never executed. Later rounds are not yet
  validated.
- Tiny Toon Adventures: Acme All-Stars (verified dump, `796c0297...`,
  GM T-95146-00 region UJ, registered as
  `GameId::TinyToonAdventuresAcmeAllStars`) boots through title/member
  select into the soccer event in active play (clock/score advancing,
  directional input verified by divergence), zero exceptions; the
  Fusion title capture matches ours. Other events are not yet validated.
- Tony La Russa Baseball '95 (verified dump, `abcc06c4...`,
  GM T-50846-00 region UEJ, registered as `GameId::TonyLaRussa95`)
  boots through setup/matchup into in-game pitch views (scorebug,
  MPH, half-inning flips under CPU play to 12000f), Start confirms and
  A swing verified, zero exceptions; the Fusion title capture matches
  ours. Player pitching input was not isolated (CPU auto-throws when
  idle); later innings/season play are not yet validated.
- European Club Soccer (verified dump, `50762411...`, header
  "Club Soccer (Console Edition)", GM T-70046-00 region E, registered
  as `GameId::EuropeanClubSoccer`) boots through attract/main menu/
  European Cup screens into a live first-half match (B dismisses the
  pre-match card and kicks off; D-pad play verified by divergence),
  zero exceptions; the Fusion attract-match capture matches ours.
  Arcade-mode kickoff was not separately verified.
- XZR (verified dump, `a0d8e6f7...`, GM T-49093-00 region J,
  registered as `GameId::Xzr`) boots through title/intro dialogue into
  first-town control — **B confirms** (Start/A/C do not advance the
  title), Right verified with camera scroll, deterministic across
  runs, zero exceptions; the Fusion title capture matches ours.
  Battles/dungeons past the opening are not yet validated.
- Zany Golf (verified dump, `63ec1440...`, headerless image,
  registered as `GameId::ZanyGolf`) was blocked by defect 59; with the
  headerless-validation fix it boots through the credits/title art to
  hole 1 "Wacky Windmill" in playable aiming state, zero exceptions;
  Kega Fusion boots the same dump to its credits screen (captured).
  Later holes are not yet validated.
- Balloon Boy (Funnyworld dump, `8f36a8ea...`, homebrew header,
  unregistered) — **known issue**: title and OPTION menus are reachable
  and controllable, but START always triggers the in-ROM anti-copy
  path ("This is illegal copy cartridge", tilemap at `$2754` executed
  as code -> vector 4 -> `$200` spin) because its RAM-words check
  (`$FF4F04-$FF3BBE == $FFB8`) never passes in ours. Kega Fusion gets
  past the title to a "2 IN 1 / FUNNY WORLD" select screen (captured),
  so the check divergence is ours (timing/RAM-value dependent);
  gameplay was never reached in either here. Unregistered until START
  passes the check.
- Wheel of Fortune (dump `9fed0d19...`, GM T-83016-00 region U,
  unregistered) — **known issue**: title, main menu and the OPTIONS
  config screen work (Start/Down/Right verified), but the game then
  freezes permanently at the HOW MANY CONTESTANTS /
  contestant-intro screens in both engines (byte-identical frames,
  PC loop at `$01B0F4` polling the HV counter `$C00008` for `$E0` then
  `$DF`, then the `$FF04A1` Z80-handoff flag), before any puzzle
  round. The HV poll itself exits per frame in tracing, so the stall
  is in the following Z80/sound-handoff sequencing. Fusion title
  capture matches ours. Unregistered until a round is reached.
- The Flintstones (verified dump, `202e4133...`, GM T-11116-00 region
  U, header checksum mismatch in the dump, registered as
  `GameId::TheFlintstones`) boots through title/JOGAR menu/dialogue
  into the Leaf Rock hub with Left walk, C jump and B club verified,
  zero exceptions on those paths. **Known defect:** walking Right
  into the house wall deterministically faults (`EXC vector=4
  pc=$4EF9017A`) and parks in the `$200` halt loop — identically in
  JIT and interpreter (diffboot: no divergence), via the object
  dispatch at `$007BC4` (`JSR (A2)` from the `$83AE` table) taking a
  wild index at wall contact. Kega Fusion walks Fred to the sign
  without faulting (captured), so the divergence is in shared
  semantics/hardware state before the dispatch, not yet localized.
  Progression past the hub is not validated.
- Galaxy Force II (verified dump, `d6b08dca...`, GM T-68013-001
  region J, registered as `GameId::GalaxyForce2`) boots through
  title/Start-Options/Scene Select into Mission 1 flight (Start must
  be pressed before the ~1220f attract timeout; A confirms scene,
  steering and B-tap missiles/C speed-up verified vs baselines,
  sustained to 9000f), zero exceptions. **Known rendering defect:**
  in flight (attract and player) the playfield is covered with
  repeated fragment tiles (F/P/R/E/N glyphs) partially obscuring the
  HUD — title/menus/launch render clean. A Fusion flight capture is
  clean, confirming a VDP rendering defect in the scaling-graphics
  path; logic/score/energy are unaffected. Mission 1 completion not
  yet validated.
- Operation Europe: Path to Victory 1939-45 (verified dump,
  `75a424e4...`, GM T-76096-00 region U, registered as
  `GameId::OperationEuropePathToVictory`) boots through intro/menu/
  scenario/setup into the Scenario 1 map with cursor scroll verified,
  zero exceptions; battery SRAM declared (`$F8`, `$200001-$20FFFF`)
  but SAVE not exercised (no `.srm` created in the segment reached).
  **Known rendering glitch:** menus show scattered coloured dot tiles
  over text and map screens show repeating `C`-glyph tiles over the
  frame borders/panels (text/map logic intact); the Fusion capture
  only reached the title logo, so menu-overlay vs Fusion is
  uncompared. Unit orders/end-turn not yet validated.
- Super Hang-On menu noise (see its bullet above) shares the overlay
  pattern with the Galaxy Force II flight fragments and Operation
  Europe border glyphs — a common VDP rendering investigation item;
  each game is documented at its own bullet.
- World Series Baseball '98 (verified dump, `4a1c3288...`,
  GM MK-1244-00 region F, registered as
  `GameId::WorldSeriesBaseball98`) boots through title/GAME SELECT/
  match intro into the overhead at-bat fielding view (0-0, B/S/O
  inset), zero exceptions. **Known freeze:** from that view every
  tested input (C/A/Start/D-pad/holds/combos) has no effect —
  byte-identical frames to 18000f, CPU looping at `$04C946` on the
  `$FF98CE` frame-counter sync while the VBlank handler counter does
  advance; no pitch/swing ever occurs. The grass outfield shows a
  dense repeating squiggle pattern (uncompared vs Fusion; title
  capture matches). No battery SRAM declared. Batting view not
  reached.
- Super 15-in-1 (verified dump, `6b76a562...`, 2 MiB multicart,
  header SHOVE IT!, GM T-25036-00 region U, header checksum mismatch,
  registered as `GameId::Super15In1`) boots to its 15-games selection
  menu (Down navigates, Start launches; Fusion menu capture matches
  ours list-for-list). The resident slot 07 **SHOVE IT** reaches
  playable Room 1 (movement verified, STEP counter advances), zero
  exceptions. **Known mapper limitation:** the other 14 slots bank via
  writes to `$A13000+bankByte` (64 KiB banks mapped at `$0`, stub at
  `$17BDC` copies itself to RAM, switches, reloads SP/reset from the
  bank) which our bus ignores for <=4 MiB images (banking exists only
  for the >4 MiB Super Street Fighter II mapper, defect 42), so those
  entries fall back into the menu; verified for slots 01 and 06.
  Implementing the <=4 MiB multicart mapper (with JIT cache keying by
  bank) remains future work.
- Marko's Magic Football (verified dump, `e8e8ad8e...`,
  GM T-88086-00 region J, header checksum mismatch in the dump,
  registered as `GameId::MarkosMagicFootball`) boots through logos/
  story into the Radnor Road platformer level (Start pulses skip the
  story; Left/Right dribble verified), zero exceptions; the Fusion
  story-page capture matches ours. **Possible glitch:** B/C at the
  ball blanks the display (recoverable with Start+Right; may be an
  authentic kicked-off-screen state — not compared in Fusion);
  progression past the opening trash bin was not achieved with blind
  input.
- Zero Tolerance (verified dump, `02e98d4d...`, GM T-119146-01 region
  JUE, registered as `GameId::ZeroTolerance`) boots through
  title/character-select/briefing into the real mission (exterior
  platform -> interior, shotgun pickup, minimap), Up-forward/Left-yaw/
  B-fire/C-cycle verified against the idle baseline, zero exceptions;
  the Fusion title-menu capture matches ours. **Intermittent glitch
  candidate:** in one wall-press run the player sprite vanished and
  two blue player/weapon sprites drew below the viewport over the
  HUD (not reproduced in a similar run; gameplay continued). Enemy
  contact in real-game mode was not reached with blind input.
- OutRunners (verified dump, `abe4e8cb...`, GM T-13096-00 region U,
  registered as `GameId::OutRunners`) boots through title/mode select
  (C confirms ARCADE) into the split-screen race grid with B
  accelerating (A/C isolated as non-accelerators) and steering
  verified, zero exceptions; the Fusion vehicle-select capture also
  shows race HUD strips at the edges (the strips themselves are
  faithful), though ours garbles the spec text over them with a
  checker pattern on menu screens. **Known issue:** past the first
  fork every tested recovery leaves P1 wedged off-road at 16-19 MPH
  with the road layer frozen while timers/CPU pane continue (not a
  hard freeze); deepest reliable state is pre-fork on-road driving.
- Adventures of Mighty Max (verified dump, `0a73f920...`,
  GM T-164056-00 region U, registered as
  `GameId::AdventuresOfMightyMax`) boots through title/player-select
  (Start only confirms)/house intro into first-stage gameplay, Right
  verified with camera scroll, zero exceptions; the Fusion title
  capture matches ours. Jump was not isolated (B shows an action
  effect); later stages not yet validated.
- Aerobiz (verified dump, `ba9cf5e6...`, GM T-76046-10 region U,
  registered as `GameId::Aerobiz`) boots through the long intro
  montage (held Start skips it; pulses do not) and the full setup
  chain into the APR 1963 management screen and route-origin prompt
  (plane cursor flies with held Right, B cancels), zero exceptions;
  battery SRAM declared (`$F8`, `$200001-$203FFF`) but no `.srm`
  created in the segment reached; the Fusion montage capture matches
  ours. The route-origin confirm button was not found with tested
  inputs, so route creation is not yet validated.
- Aleste (M.U.S.H.A.) (verified dump, `dae4d047...`, GM T-35013-00
  region J, registered as `GameId::AlesteFullMetal`) boots through
  title into Stage 1 flight (Start skips the intro story; C held is
  fire — pixel-tracked — A changes satellite formation), score to
  GAME OVER and the demo loop, zero exceptions; the Fusion title
  capture matches ours. Static analysis reports one undecodable data
  word never executed. Boss/Stage 2 not reached.
- Frogger (verified dump, `8292a47c...`, GM T-50901-00 region UJ,
  registered as `GameId::Frogger`) boots through the long
  legal/rules attract cycle and title into 1P road crossing (Start
  pulses at 3300/3450; Up hops advance lanes with score, Right/Left
  verified; Start in play pauses), zero exceptions; the Fusion
  attract/rules capture matches ours. River/home rows were not
  reached with blind periodic hops (deaths/game-over loop works).
- Magical Taruruuto Kun (verified dump, `dfeff1b6...`,
  GM G-4068-00 region J, registered as
  `GameId::MagicalTaruruutoKun`) boots through title/menu/dialogue
  (A advances) into the school-corridor first stage, Right/C-jump/
  B-attack verified by paired screenshots, damage/respawn under blind
  play working, zero exceptions; the Fusion title capture matches
  ours. Later stages not yet validated.
- Mamono Hunter Yohko (verified dump, `e9f9c6f4...`, GM T-25053-00
  region J, registered as `GameId::MamonoHunterYohko`) boots through
  title into Scene 1 forest gameplay with a single Start@1800, Right/
  B-attack/A-C-jump verified, kill scoring and death/respawn working,
  zero exceptions (the constant TRAP #0/Line-A/Line-F log lines are
  the game's own scheduler/library, no vector-4); the Fusion title
  capture matches ours. Later scenes not yet validated.
- Pele! (verified dump, `5adf28ad...`, GM T-119046-00 region JUE,
  registered as `GameId::Pele`) boots through title/setup (Milan vs
  Quito defaults)/splash into kickoff and open play (B starts play,
  D-pad verified, Start pause menu navigable), sustained to 9600f,
  zero exceptions; the Fusion title capture matches ours. Later
  match flow not yet validated beyond open play.
- Quad Challenge (verified dump, `168ce5e2...`, GM T-14056-00 region
  U, header checksum mismatch in the dump, registered as
  `GameId::QuadChallenge`) boots through intro/title/menus into
  Heat 1 split-screen racing with B accelerating (A/C isolated as
  non-accelerators) and Left/Right steering verified, zero
  exceptions; the Fusion intro capture matches ours (lap-1 timer
  retirement under blind steering is the game's time limit, not a
  freeze). Static analysis reports one undecodable data word never
  executed. Lap 2 not reached with blind input.
- Ransei no Hasha (verified dump, `be22be18...`, GM T-20053-00
  region J, registered as `GameId::RanseiNoHasha`) boots through
  intro/confirm into the national and provincial maps with a general
  order successfully issued (CP/income/石高 changed; A needs 30-40f
  holds in menus, B cancels), zero exceptions; battery SRAM declared
  (`$F8`, `$200001-$203FFF`, persistence not exercised headlessly);
  the Fusion intro capture matches ours. The right-edge command
  icons are partially clipped in ours (may be faithful); tactical
  battle entry was not reached.
- Strider (verified dump, `ff8833e0...`, GM 00001112-00 region UE,
  registered as `GameId::Strider`) boots through title/menu into
  Stage 1 Kazakhskaya CCP combat (second Start confirms; B saber
  slash in a <12f window, A/C jump, Right walk verified), kill
  scoring and death/respawn working, zero exceptions; the Fusion
  attract capture matches ours. Zone 2+ not yet validated.
- Super High Impact (verified dump, `c24e51da...`, GM T-81146-00
  region EU, registered as `GameId::SuperHighImpact`) boots through
  title/team-select (Down required before confirm — index starts
  blank)/play-select into live match loop (snap -> tackle/fight ->
  next down with clock advancing), A confirms/snaps, zero exceptions;
  the Fusion capture shows its logo/title transition. Mid-play
  directional control and fight-button timing were not isolated;
  later downs/season play not yet validated.
- HardBall '95 (dump `05543203...`, GM T-119176-00 region F,
  unregistered) — **known issue**: boots to the Accolade logo and
  freezes there in both engines (VBlank-handler frame counters
  `$FFFF1A5C/$FFFF1A60` advance to frame ~226 then stop; main thread
  parks in its STOP wait loop at `$048528` targeting the stalled
  `$1A60` counter; pad word `$FFFF1334` stays 0). No input (either
  port, 3/6-button, early holds, interpreter) has any effect; no
  exceptions. Kega Fusion passes the logo to an at-bat view
  (Montreal vs Florida, captured), so the stall is in our
  interrupt/STOP sequencing around the handler's `$FFFF1856` gate.
  Battery SRAM is declared (`$F8`, `$300001-$30FFFF`) but never
  reached. Unregistered until the title/menu is reached.
- Super Off Road (dump `cbe95c92...`, GM ACLD010-00 region U,
  unregistered) and Shadow of the Beast (dump `200c65b9...`,
  GM T-50266-00 region U, unregistered) — **known issue (shared)**:
  both spin forever in their Z80 bus-request poll at `$A11100`
  (Super Off Road at `$000730` before the title; Beast after its EA
  logo at `$01EB30`), waiting for the status byte to read nonzero
  after `MOVE.W #$0100,$A11100`, which our defect-37 polarity
  (granted=0) can never produce; inverting the polarity instead
  breaks Beast's earlier boot path (EA logo/upload sequence), so the
  real semantics need a delayed-grant model (request pending reads 1
  while the Z80 finishes its bus cycle, then granted reads 0).
  Identical in JIT and interpreter, zero exceptions before the poll.
  Kega Fusion boots both to playable screens (Super Off Road race
  track, Beast title card — captured). Both stay unregistered until
  the delayed-grant handshake is implemented and 3 Ninjas Kick Back
  (defect 37) is regression-checked against it.
- Warlock (verified dump, `f2c0ad06...`, GM T-81446-00 region JUE,
  registered as `GameId::Warlock`) boots through logos/title/options/
  story attract (Start/A/B/C at title open Options; sustained Right
  is the only input that progresses the post-Start black state), zero
  exceptions. **Known issue:** pressing Start to play fades to a pure
  black screen by ~1050f with execution parked in a loop (~$0094A4,
  1408 blocks); only sustained Right advances it through silhouette
  illustrations back to the title loop (checked to 30000f) — no stage
  is ever visible, suggesting the palette/first-level upload never
  lands (same upload-chain family as Mega-Lo-Mania above). The Fusion
  title capture matches ours. First stage not validated.
- AAAHH!!! Real Monsters (verified dump, `64922a43...`,
  GM T139066-00 region "4", registered as
  `GameId::AaahhRealMonsters`) boots through title/cutscene into the
  first cave stage (Start/A pulses advance the cutscene), Right
  verified with camera scroll, zero exceptions; the Fusion title
  capture matches ours. Jump/attack were not isolated and blind
  Right stalls at a pink-mass obstacle; deeper progression not yet
  validated.
- Action 52 (verified dump, `dec23d16...`, GM T-00000-00 region UJE,
  header checksum mismatch in the dump, registered as
  `GameId::Action52`) boots to its 52-game selection menu (Start
  exits the logo loop; Down/Up/Right navigate, Start launches) and
  entries 01 BONKERS and 02 DARKSYNE reach gameplay boards/HUD
  (Bonkers dot movement verified) with no mapper writes in the image
  (fixed-offset entries), zero exceptions; the Fusion capture shows
  a launched entry's gameplay. The other 50 entries are unverified.
- Hit The Ice (verified dump, `b19c2f51...`, GM T-11096-00 region U,
  header checksum mismatch in the dump, registered as
  `GameId::HitIce`) boots through title/mode/team menus into a live
  1P match (faceoff, clock, goal-area play to 7200f), sustained Right
  verified vs baseline, zero exceptions; the Fusion title capture
  matches ours. No goal was scored under scripted play.
- The Incredible Crash Test Dummies (verified dump, `1627739b...`,
  GM T-081246-00 region JUE, registered as
  `GameId::IncredibleCrashTestDummies`) boots through title/cutscene
  (A advances panels) into the first-stage exterior (DUMMY PARKING ->
  CRASH CENTER), Left/Right verified with scrolling, zero exceptions;
  the Fusion title capture matches ours. The blue car is a solid
  blocker in tested scripts; the indoor attract level was not reached
  via the player path.
- Micro Machines 2 Turbo Tournament (verified dump, `57fa3662...`,
  GM T-120096-50 region JUE, header checksum mismatch in the dump,
  registered as `GameId::MicroMachines2TurboTournament`) boots
  through menus into Race 1 and completes it (podium, player 4th)
  with B accelerating and A braking (isolated vs no-input), steering
  verified, then Race 2 driving, zero exceptions; the Fusion title
  capture matches ours. Static analysis reports one undecodable site
  never executed.
- Might and Magic III: Isles of Terra (verified dump, `37d02ae1...`,
  GM T-XXXXX-XX region U, header checksum mismatch in the dump,
  registered as `GameId::MightAndMagicIII`) was blocked at new-game
  init by defect 61; with the forced battery-SRAM mapping it boots
  through intro/credits/title into the first-person town view with
  the default party, zero exceptions; the Fusion intro capture
  matches ours. Exploration beyond the first view and save
  persistence are not yet validated.
- The Misadventures of Flink (verified dump, `19efa6d3...`,
  GM T-113046-00 region E, registered as
  `GameId::MisadventuresOfFlink`) — **known defect, partial**: static
  analysis is COMPLETE, but boot deterministically faults during the
  tile-upload loop (~550f, `EXC vector=4 pc=$660034E4`) into the
  game's own exception reporter, freezing on multicolour tile noise;
  no title/gameplay is ever visible and no input has any effect
  (identical in scope to the Flintstones dispatch fault: a wild
  computed jump during first-load object/tile processing). Kega
  Fusion boots it to its title art (captured). Unregistered known
  issue; not validated to any playable scene.
- Pachinko Kuunyan (verified dump, `e941e8ba...`, GM T-73013-02
  region J, registered as `GameId::PachinkoKuunyan`) boots through
  story/title menu into the controllable multi-screen town (gate,
  parlor exterior, stalls), D-pad movement verified, zero
  exceptions; the Fusion story capture matches ours. The parlor
  interior/machine screen was not reached despite ~27 calibrated
  door-entry attempts (tile-quantized movement), so pachinko play is
  not yet validated.
- Pat Riley Basketball (verified dump, `31452b7a...`, GM MK-1201-00
  region U, registered as `GameId::PatRileyBasketball`) boots through
  title/menus (Start confirms; A does not)/team-select/roster into
  live court play with clock/score advancing (Right verified by
  state divergence from 9600f), zero exceptions; the Fusion title
  capture matches ours. Later quarters/season play not yet validated.
- PGA Tour Golf II (verified dump, `8ff58e4a...`, GM T-106113-00
  region J, registered as `GameId::PgaTourGolf2`) boots through
  menus/course select into Hole 1 play with Strokes 1-2 executed
  (A confirms menus, B is the 3-click swing; dense taps needed),
  zero exceptions; battery SRAM declared (word, `$E0`) but
  persistence not exercised; the Fusion title capture matches ours.
  Scripted drives land short/sideways (3-click timing sensitivity,
  recorded as observed behaviour). Static analysis reports two
  undecodable data sites never executed.
- Phantom 2040 (verified dump, `afd44a84...`, GM T-139036-50 region
  "8", registered as `GameId::Phantom2040`) was halted stock by
  defect 60; with the PAL version override it boots through title/
  story (A advances)/city map into Stage 1 controllable (Right/
  A/B actions and C jump verified), zero exceptions; Fusion -eur
  reaches its title menu (captured) while Fusion -usa halts black
  exactly like stock ours did. Static analysis reports 4 undecodable
  data sites never executed. Later stages not yet validated.
- Scooby-Doo Mystery (verified dump, `39f81f82...`, GM T-81526-00
  region JUE, registered as `GameId::ScoobyDooMystery`) boots through
  title/sub-menu/exterior dialogue into The Lobby investigation
  scene (Start confirms menus — A alone does not; A advances
  dialogue; Down/Left party movement verified), zero exceptions; the
  Fusion title capture matches ours. The lobby's three-panel
  diagonal-band framing (characters occluded behind bands) reads as
  intentional multi-view framing in both. Verb-menu actions beyond
  movement not yet validated.
- Show do Milhao 2 (verified dump, `7accf499...`, TECTOY 2001-03,
  header checksum mismatch in the dump, registered as
  `GameId::ShowDoMilhao2`) boots through title/name-entry/scoreboard
  into three answered questions (Down moves the answer cursor, A
  selects + S/N confirms; wrong answers return to title by design),
  zero exceptions; the Fusion title capture matches ours. Later
  prize rounds not yet validated.
- Spider-Man vs. The Kingpin (verified dump, `74a8ec0c...`,
  GM MK-1016-00 region U, registered as
  `GameId::SpiderManVsTheKingpin`) boots through title/menu (second
  Start confirms; A/C do not)/cutscene into the opening street with
  the policeman and mugger defeated (B punches, C jump verified),
  zero exceptions; the Fusion title capture matches ours. Apartment
  climb/interior entry was not achieved with tested inputs (wall
  stick/drop-back observed); Spider-Man's sprite also blinks out
  while being shot at the screen edge (minor, logic unaffected).
- Star Trek: Deep Space Nine — Crossroads of Time (verified dump,
  `fb5be05f...`, GM T-132016-00 region U, registered as
  `GameId::StarTrekDeepSpaceNineCrossroadsOfTime`) boots through
  title/intro dialogue into the Ops room controllable (Left/Right
  traversed with camera scroll; reaching the console triggers Odo's
  Security message), zero exceptions; the Fusion title capture
  matches ours. Static analysis reports one undecodable site never
  executed. Turbolift entry and later scenes not yet validated.
- Team USA Basketball (verified dump, `962d674c...`, GM T-50376-00
  region U, header checksum mismatch in the dump, registered as
  `GameId::TeamUsaBasketball`) boots through title/options/country/
  intro into live play (Right verified) with clock/foul logic running
  to 15000f, zero exceptions. **Known rendering defect:** from the
  options screen onward the background plane is severely corrupted
  (dense vertical stripes on menus, repeating tile motif for the
  court floor) while sprites/HUD/text remain correct — same overlay
  family as Galaxy Force II below; the Fusion title capture is clean.
  Mid-play directional control beyond Right not isolated.
- Thunder Force III (verified dump, `ba651a42...`, GM T-18033-00
  region JU, registered as `GameId::ThunderForceIII`) boots through
  title/stage-select into Stage 1 Hydra flight (B held fires —
  isolated against A/C holds; D-pad movement verified in all
  directions), GAME OVER/continue/title flow intact, zero exceptions;
  the Fusion attract capture matches ours. Static analysis reports
  six undecodable data sites never executed. Later stages not yet
  validated.
- Top Pro Golf 2 (verified dump, `6ffb65e7...`, GM T-73043-00 region
  J, registered as `GameId::TopProGolf2`) boots through
  menus/course select into Hole 1 with Strokes 1-2 executed (B is the
  swing; dense A taps advance cards/menus), zero exceptions (the
  constant TRAP #7 log lines are the game's own);
  battery SRAM is not declared. The Fusion title capture matches
  ours. A red/yellow garbled-looking overlay in one ball-flight frame
  was not isolated (possible trajectory/message rendering, unverified
  vs Fusion flight).
- Wild Snake (verified dump, `5888ab12...`, GM T-124066-00 region U,
  registered as `GameId::WildSnake`) boots through title/OPTIONS into
  live puzzle play advancing NESTLING -> GARTER SNAKE -> WATER SNAKE
  (Left/Right/Down steer verified by score/pixel divergence; Up had no
  effect in the tested window), zero exceptions; the Fusion title
  capture matches ours. Static analysis reports four undecodable data
  sites never executed.
- World of Illusion (verified dump, `51e48f9f...`, GM MK-1070-00
  region U, registered as `GameId::WorldOfIllusion`) boots through
  title/story/card menus (C confirms PLAYER/1P cards, Start exits to
  game) into Level 1 Enchanted Forest controllable as Mickey (1P):
  Right walk/scroll, C jump and B attack verified, zero exceptions
  (TRAP/HInt log lines are interrupt noise); the Fusion title capture
  matches ours. Later levels not yet validated.
- Zoom! (verified dump, `3199b6fc...`, GM G-4023-00 region JU,
  registered as `GameId::Zoom`) boots through logo/player-select into
  the first board with full D-pad movement verified by paired
  screenshots (input only accepted after the intro, ~3300f), score/
  timer advancing to 7200f, zero exceptions; the Fusion logo capture
  matches ours. Static analysis reports one undecodable data site
  never executed. Later boards not yet validated.
- Aa! Harimanada (verified dump, `5e8628ad...`, G-4086 region J,
  registered as `GameId::AaHarimanada`) is a sumo-wrestling fighter
  (not mahjong): boots through title/menu (Down moves cursor, A
  confirms) into a bout vs Tateyama with grapple/KO/continue/retry
  flow working (Start skips the entrance demo), zero fault exceptions
  (constant TRAP #4 lines are the game's own); the Fusion title
  capture matches ours. Player attack landing was not isolated
  (scripted inputs change bout state but the scripted player still
  loses Bout 1); later tournament bouts not validated.
- Advanced Daisenryaku (verified dump, `47360b90...`, GM 00005505-01
  region J, registered as `GameId::AdvancedDaisenryaku`) boots through
  menu/scenario card/narrative into the Case White hex map with
  cursor movement and unit command menu verified (4f taps = 1 step;
  A confirms); battery SRAM declared (`$F8`, `$200001-$20FFFF`, 64 KiB)
  but no `.srm` created in the segment reached (Load dialog empty);
  the Fusion map capture matches ours. STANDARD mode start was not
  achieved (scenario load path); battle resolution not yet validated.
- Air Buster (verified dump, `5ccc81df...`, GM T-33026-00 region U,
  header checksum mismatch in the dump, registered as
  `GameId::AirBuster`) boots through title into Phase 1 Seaside Front
  flight (Start at the title prompt; B held fires — isolated by
  score/projectile differentials vs A/C holds), zero fault exceptions
  (constant TRAP #1/#2/#3 lines are the game's own); the Fusion title
  capture matches ours. The 2P HUD reads GAME OVER in solo mode
  (intended). Later phases not yet validated.
- American Gladiators (verified dump, `0c5e5d3c...`, GM T-83056-00
  region U, registered as `GameId::AmericanGladiators`) boots through
  title/main menu/both name entries to GAME ON! and its logo/marquee
  intro (Down/Right/A verified in menus and name grid), zero
  exceptions; the Fusion title capture matches ours. No controllable
  event/minigame was reached by 14000f (marquee loop; may need a
  second-player ready or longer intro) — event play not validated.
  Start inside name entry switches to a dark blue-only screen until a
  second Start restores the palette (observed, recoverable).
- Clay Fighter (verified dump, `832d0139...`, GM T-125036-00 region U,
  registered as `GameId::ClayFighter`) boots through intro/title/VS
  into a live first fight (Bad Mr. Frosty vs Helga) with a KO
  sequence reached under aggressive scripted input, zero exceptions;
  the Fusion title capture matches ours. P1 attack landing/jump were
  not cleanly captured (whiffs against constant CPU jumping).
- College Football USA 97 (verified dump, `4593f42c...`,
  GM T-172126-01 region "4", registered as
  `GameId::CollegeFootballUSA97`) boots through title/menus into the
  Florida-Nebraska playbook and live plays (run, 2nd & 8 presnap,
  punt return) advancing under idle input after Starts-only entry,
  zero exceptions; battery SRAM declared (`$F8`, `$200001-$203FFF`)
  but persistence not exercised; the Fusion title capture matches
  ours. Human live-play button mapping was not established (CPU/demo
  drives idle play), and post-playbook C presses return to title
  (avoid C after play selection). Static analysis reports 17
  undecodable data sites never executed.
- Congo: The Game (verified dump, `87e26355...`, GM 00000001-00
  region JUE, nonstandard 1015094-byte image, header checksum zeroed,
  registered as `GameId::CongoTheGame`) boots through its
  splash/logo/title cycle into the opening river-boat section
  (dense Start+A pulses in the title window; boat auto-scrolls
  downstream), zero exceptions; the Fusion splash capture matches
  ours. **Known issue:** the boat section freezes at the cliff
  framing (byte-identical frames to 15000f; only a later Start exits
  to title) and no on-foot stage or steering/attack response was
  observed in the boat — first playable stage not validated.
- Fantasia (verified dump, `4350f748...`, GM MK-1021-00 region U,
  registered as `GameId::Fantasia`) boots through title (Start only
  registers at the prompt, not during boot/demo — demo ignores all
  input bit-identically) and options into Stage 1 tower-interior
  play (Right exits the ready-state, C jump verified by differential,
  score to 3600 by 6500f, death/restart flow works), zero exceptions;
  the Fusion title capture matches ours. Static analysis reports
  four undecodable data sites never executed. First stage not
  completed; A/B spell effects not isolated.
- Ferias Frustradas do Pica-Pau (verified dump, `e3f0a300...`,
  GM T-274016-00 region F, registered as
  `GameId::FeriasFrustradasDoPicaPau`) boots through copyright/title
  (attract demo ignores the pad bit-identically) and the manual
  Start path (long black load -> story scroll) into Stage 1
  countryside play, Right verified (walk/scroll/collectible vs idle
  baseline), zero exceptions; the Fusion title capture matches ours.
  Jump/attack were not isolated; later stages not yet validated.
- Fire Mustang (verified dump, `9c4a43fc...`, GM T-11123-00 region J,
  header checksum mismatch in the dump, registered as
  `GameId::FireMustang`) boots through title/briefing into Stage 1
  flight (Start at title, Start at briefing launches; B gunfire and
  C bombs verified by score differentials), zero exceptions; the
  Fusion title capture matches ours. HUD microtext renders
  garbled/squiggled in ours (unverified vs Fusion flight); death on
  idle/fixed input is faithful gameplay (CONTINUE screen).
- Jammit (verified dump, `ec2ecedd...`, GM T-70296-00 region U,
  registered as `GameId::Jammit`) boots through title/CHOICES/
  character-select/bet into live 1-on-1 street-court play (A shoots —
  ball airborne vs byte-identical idle baseline; Right movement
  verified), zero exceptions; the Fusion title capture matches ours.
  Static analysis reports three undecodable data sites never
  executed. Left/B/C actions not isolated.
- Joe Montana Sports (NFL Sports Talk Football) (verified dump,
  `b62bc5b3...`, GM MK-1216-00 region U, 1.5 MiB flat image with no
  bankswitching observed, registered as
  `GameId::JoeMontanaSports`) boots through title/Game Select into
  kickoff and a completed scrimmage play (Start confirms, B picks
  plays, A snaps, Right during play moves the ball carrier), zero
  exceptions; the Fusion title capture matches ours. The game clock
  read 05:00 in every field screenshot through a full play (down/
  ball advanced normally) — possibly slow-ticking by design, flagged
  for Fusion comparison of clock behaviour.
- Mystical Fighter (verified dump, `2b358a71...`, GM T-11143-00
  region U, header checksum mismatch in the dump, registered as
  `GameId::MysticalFighter`) boots through title/menu (Start@2000
  timing matters) into Stage 1 bridge/temple combat, clearing the
  first locked wave (score 8800) into a second area, Right/A/lane
  shifts verified deterministically, zero exceptions; the Fusion
  title capture matches ours. Stage/boss completion not reached.
- NBA Live '98 (verified dump, `9de38bd9...`, GM T-172186-00 region
  F, registered as `GameId::NbaLive98`) boots through all menus into
  Exhibition Starting Lineup, where court load reproducibly crashes
  with the game's own "SEGA Library Internal Error" (illegal
  instruction at `$A00280`; Boston opponent: "checksmgr watch
  id=353") — also with no input (auto-advance). **Practice mode
  reaches live court play** (Chicago court, D-pad displacement
  verified by pixel differential vs idle), zero exceptions there;
  menu backgrounds show repeating teal tile corruption and Starting
  Lineup names render as `.....` in ours. Registered with those
  known issues; Fusion title capture matches ours.
- Rampart (verified dump, `50b8982c...`, GM T-48106-00 region UE,
  registered as `GameId::Rampart`) boots through title/player-select/
  map into build phase and battle phase, completing a full
  build->battle cycle into round 2 unaided (Right build-frame
  movement and B placement verified by pixel-diff), zero exceptions;
  the Fusion title capture matches ours (its title also shows the
  green checkerboard backdrop seen in our build phase).
- RBI Baseball '93 (verified dump, `9812b059...`, GM T-48196-00
  region UEJ, registered as `GameId::RbiBaseball93`) boots through
  setup/team/pitcher selects into both half-innings in play (Top 1
  batting with C interaction; Bottom 1 pitching with A — Down-arrow
  side pitches in the '95 edition's successor UI are direct here),
  zero exceptions; the Fusion title capture matches ours. B had no
  detectable at-bat effect. Distinct dump from RBI Baseball 3/'95.
- Road Rash 3 (verified dump, `1da6a37c...`, GM T-50966-00 region
  UEJ, registered as `GameId::RoadRash3`) boots through credits/
  menus into the first race with B accelerating (isolated vs C/Up
  holds), Left/Right steering and crash behaviour verified, gaining
  positions from 15th, zero exceptions; the Fusion credits capture
  matches ours. Later tracks/bike upgrades not validated.
- Slaughter Sport (verified dump, `fb3746a8...`, GM T-56046-00
  (garbled header fields) region UE, registered as
  `GameId::SlaughterSport`) was blocked at boot by defect 62 (STOP
  never woke; CRAM zero, Z80 never started); with the STOP-wake fix
  it boots through the attract TOP WARRIORS screen into arena
  gameplay (scripted Start pulses reach the PAUSE overlay over the
  arena), zero exceptions; the Fusion title capture matches ours.
  Header serial/checksum fields in the dump are garbled (stored
  FFFF vs computed) but do not affect play.
- Soldiers of Fortune (verified dump, `6566228d...`, GM T-124016-00
  region U, 1.5 MiB flat image, registered as
  `GameId::SoldiersOfFortune`) boots through intro/character selects
  (A confirms both; C at Player-2 select cancels — avoid) into World
  1 Level 1 with both mercenaries moving/firing (score advances),
  zero exceptions; the Fusion story capture matches ours. **Known
  rendering glitch:** the forest level background renders as dense
  vertical stripes with glyph-like tiles along the bottom in all
  gameplay shots (sprites/HUD correct) — same overlay family as
  Galaxy Force II/Team USA above; Fusion gameplay comparison still
  pending (title/story captures only). Static analysis reports two
  undecodable data sites never executed.
- Tony La Russa Baseball (1993) (verified dump, `62902f50...`,
  GM T-50546-01 region U, registered as `GameId::TonyLaRussa93`) boots
  through matchup/field-type/stadium screens into the pitch view
  (direct pitch shortcuts: Down = Slider verified with an 84 MPH
  strike; at-bat resolves to next batter and Bottom 1 pitching
  progresses), zero exceptions; the Fusion title capture matches
  ours. Distinct dump from the registered '95 edition. Later
  innings not validated.
- True Lies (verified dump, `dcf74cd6...`, GM T-81386-00 region F,
  registered as `GameId::TrueLies`) boots through title into the
  chateau courtyard/mall combat areas and the interior briefing
  (objective: attach modem upstairs), Right/B verified by
  differential screenshots, zero fault exceptions (recurring
  Line-A/F-style TRAPs are the game's own); the Fusion title capture
  matches ours. Free movement inside the briefing-gated interior and
  later stages not yet validated. Static analysis reports two
  undecodable data sites never executed.
- Two Crude Dudes (verified dump, `ec81bd38...`, CLUDE BUSTER,
  GM T-13026-00 region J, registered as `GameId::TwoCrudeDudes`)
  boots through story/title (third Start confirms 1P START) into
  Stage 1 belt-scroll combat past the first arena into the second
  encounter (score 1300; B punch "KRAK" and A contact effects
  verified), zero exceptions; the Fusion story capture matches ours.
  Static analysis only covers the entry stub (INCOMPLETE, one data
  site) with no runtime effect. Jump/grab not isolated.
- WarpSpeed (verified dump, `80210b85...`, GM ACLD014-00 region JUE,
  registered as `GameId::WarpSpeed`) boots through title/intro
  (A advances)/main menu/briefing/ship screens into cockpit flight
  (D-pad steering, B photon guns edge-triggered, C scanner/status
  verified; A missiles unverifiable on the Stinger's 00 loadout),
  zero exceptions; the Fusion title capture matches ours. Enemy
  kills/score were not achieved in scouted runs (timed Hyperwave
  Receiver challenge event observed in a variant run).
- World Championship Soccer (verified dump, `e25ab490...`,
  GM 00004009-03 region JU, 256 KiB, registered as
  `GameId::WorldChampionshipSoccer` — distinct dump from the
  registered World Cup Soccer) boots through title/team/member
  selects (position-exact map hit boxes for Brazil/USA) into a live
  BRA-USA Test Match with running clock, Right dribble and A kick
  verified, zero exceptions; the Fusion title capture matches ours.
  Tournament mode beyond Test Match and later matches not validated.
- Yuu Yuu Hakusho Gaiden (verified dump, `a2256913...`, GM G-5523-00
  region J, registered as `GameId::YuuYuuHakushoGaiden`) boots
  through title/story dialogue (A/C advances)/adventure command menu
  into its first turn-based battle and exits back to adventure play
  (Down+A selects Move; HP bars deplete both ways), zero exceptions;
  the Fusion title capture matches ours. Later areas/battles not yet
  validated.
- Addams Family Values (verified dump, `4d56acdb...`, GM T-164046-00
  region "8", registered as `GameId::AddamsFamilyValues`) boots stock
  (no region override needed despite the digit-only region string)
  through the title/OPTIONS/PASSWORD menu (Start alone confirms) into
  the top-down mansion garden first area: Uncle Fester spawns on the
  south bridge, an NPC wanders the garden live, and Up/Right walking
  with camera scroll and foreground-tree depth occlusion are verified,
  zero exceptions; the Fusion boot capture matches (licence screen).
  Jump/attack (A/B/C) pose effects were not captured; later areas not
  validated.
- Asterix and the Power of the Gods (verified dump, `517327e5...`,
  GM MK-1095-00 region "8", registered as
  `GameId::AsterixAndThePowerOfTheGods`; defect 60 digit-only-region
  class) stock halts on the "DEVELOPED FOR USE ONLY WITH PAL AND
  FRENCH SECAM MEGA DRIVE SYSTEMS" splash loop under USA (0x80) and
  PAL-only (0x40), so `Machine::start` reports export+PAL (0xC0) for
  this hash. With the override: CORE/copyright/licence -> language
  select (A confirms English) -> title (PRESS START) -> START GAME ->
  top-down world map (avatar auto-walks to a junction; Up takes the NE
  path to Roman Camp - Compendium, Right/Down/Start/A are no-ops
  there) -> camp-path Stage 1: Asterix walks Right with camera scroll
  (tents, rocks, foreground trees) and reaches the gatehouse guard
  dialogue ("NO GAULS ALLOWED..."), 14,700-14,750f; zero exceptions,
  verified stock after the override. Enemy combat was not seen within
  16,200f and later stages are not validated.
- Baby's Day Out (verified dump, `fbb5ed91...`, GM T-112056-00 region
  U, registered as `GameId::BabysDayOut`) boots through the title
  (START/PASSWORD/CREDITS; Start) and stage intro/password card (A
  dismisses) into the Kidnapper's Hideout first stage: the player's
  guardian angel flies Up/Right/Left over the crawling baby, A
  dismisses the tutorial help boxes, the HUD score advanced 0->1 and
  the in-game timer ran; zero exceptions; static analysis reports one
  undecodable data word never executed (INCOMPLETE). Fusion boot
  capture matches (licence screen). Down/B/C effects were not
  verified; later stages not validated.
- Bill Walsh College Football '95 (verified dump, `81a62d8a...`, GM
  T-50826-00 region U, registered as
  `GameId::BillWalshCollegeFootball95`) boots through High
  Score/title (Start), GAME SET UP, both-port team select (Right
  readies P1), the Tallahassee intro, pre-game menu and the
  Receive/Kick/Defend choice (C confirms Defend); before defect 64 the
  gameplay load froze black (or static on the Start-only branch) at PC
  `$070944` with CRAM zero -- the same EA VDP-queue corruption as the
  '96 edition. After the decoder fix: the defensive play-call screen
  (NOTRE DAME vs FLORIDA STATE, formation cards) and the live-game
  pause menu (Resume Game / Replay-Normal / Replay-Reverse / Team
  Rosters over the 0-0 scoreboard) are reached with zero exceptions.
  Battery SRAM is declared (`$F8`, `$200001-$203FFF`), no save
  round-trip. Fusion boot capture matches (licence screen). Later game
  flow not validated.
- Bonanza Bros. (verified dump, `8e0a42f8...`, GM G-4046-00 region
  JUE) -- **known issue, not registered**: analysis COMPLETE; boots
  through story/title/demo and Start advances into real split-screen
  Stage 1 (Mobo at the west doorway, guard patrolling, TIME counting
  from 3:00, EXIT meter, PRESS 2P START sign in the empty P2 strip),
  zero exceptions. Input reaches P1 (facing/pose changes, 15-20 px
  translation inside the spawn pocket) but no tested direction, route
  or button combo moved Mobo past the pillar/doorway into the main
  room, so first-room control is unverified. Fusion title capture
  matches ours (title art).
- Brett Hull Hockey '95 (verified dump, `2498de5f...`, GM T-119076-00
  region JUE, registered as `GameId::BrettHullHockey95`) analysis
  COMPLETE; boots through title (Start) and the 1P/Exhibition menu
  (Down moves, Start confirms) into live rink play: faceoff around the
  circle with the controlled-player ring/name label, and Right/Left
  holds change the scene/camera vs the identical-input baseline, zero
  exceptions. Note C on the Exhibition row opens the SPORTS PAGE
  standings/attract branch (pad ignored there) -- confirm with Start.
  Fusion boot capture matches (title art). In-play A/B/C and clock
  readout were not isolated; later periods not validated.
- Double Dragon 2 (verified dump, `6967d219...`, GM T-74023-00 region
  J, registered as `GameId::DoubleDragon2`) analysis COMPLETE (3799
  instructions); boots through the title/menu chain (Start x3: 1
  PLAY -> START/OPTION -> stage) into Stage 1 belt-scroll combat:
  Right walk with camera scroll, A/C punch and B flying-kick poses
  verified by isolation screenshots, TIME counting 97->85 with lives
  and POW meters responding; the attract demo self-plays and returns to
  the title cleanly; zero exceptions/glitches. A/C taps during an enemy
  grapple are ignored (game behaviour). Blind mashing did not land a
  kill (score 0); stage clear/boss and 2P are not validated. Fusion
  boot capture matches (title art).
- Double Dragon 3 (verified dump, `7ced0a24...`, GM T-081166-00 region
  U, registered as `GameId::DoubleDragon3`) analysis COMPLETE; the
  Start chain (>=1500f first press) advances title -> story -> mission
  map -> Mission 1 America Weapon Shop street stage: Right walks with
  camera scroll, the A/C/B attack pattern knocks enemies down, Billy's
  health drops 250->040 under hits, Start toggles pause; blind play
  reaches CONTINUE/GAME OVER/black fade and returns cleanly to the
  title; zero exceptions/glitches (HUD text over the POWER sign is the
  stage background). Per-button attack mapping was not isolated; later
  missions not validated. Fusion boot capture matches (Flying Edge
  logo).
- Double Dragon V (verified dump, `cfc66d52...`, GM T-97106-00 region
  U, 3 MiB, registered as `GameId::DoubleDragon5`) analysis COMPLETE;
  the Start chain (title logo -> mode menu -> character grid -> Billy
  Lee stats page -> fight intro) reaches the first fight: Billy Lee vs
  Countdown on the Hotel street, round timer 76, both health bars live.
  Right walk, attack taps (a "200" score pop-up and Countdown stagger
  absent in the movement-only run) and Up+Right jump are verified;
  zero exceptions/glitches. C on the character grid does not confirm
  (Start does); the specific attack button landing the hit was not
  isolated; later fighters not validated. Fusion boot capture matches
  (licence screen).
- Double Dribble (verified dump, `b9c23529...`, domestic HYPER DUNK /
  international DOUBLE DRIBBLE THE PLAYOFF EDITION, GM T-95126-00
  region U, registered as `GameId::DoubleDribble`) analysis COMPLETE;
  the Start/Down/A/Up chain (with mirrored P2 confirms) advances title
  -> GAME SELECTION -> EXHIBITION -> VERSUS MODE -> TEAM SELECT (Utah
  vs New York) -> lineups -> tip-off into live court play: clock
  04:52->04:04 ticking, players/camera moving, and post-tip-off
  D-pad/A/B/C holds change the run vs baseline, zero exceptions.
  Observations: the SHOT 24.0 readout was unchanged in the sampled
  in-game frames, the score stayed 000-000 through 12,600f (no basket
  in that window), and one clock glyph read oddly in an input run
  (font/overlay misread). Fusion boot capture matches (Konami logo).
  Full-quarter/game flow not validated.
- Ecco Jr. (verified dump, `bc4c5e65...`, GM MK-1554-00 region UJE,
  registered as `GameId::EccoJr`) boots through SEGA/title ("PRESS
  START!"; narrow first-Start window) -> three-dolphin menu -> Home Sea
  intro card ("USE YOUR SONAR TO FIND YOUR FRIENDS...") -> Home Sea
  level: Right/Down/Left/Up swimming with camera scroll verified (Up
  reaches the surface), C forward thrust, A/B identical sonar arc; zero
  exceptions. Static analysis reports 2 undecodable data sites never
  executed (INCOMPLETE). Fusion boot capture matches (ECCO Jr. title).
  A transient HUD overlap by rock tiles at some scroll positions was
  observed but not classified; later areas/objectives not validated.
- ESPN Baseball Tonight (verified dump, `956cdf4e...`, GM T-93056-00
  region U, registered as `GameId::EspnBaseballTonight`) analysis
  COMPLETE; the A/Start menu chain (Exhibition -> team select -> Padres
  lineup) reaches Top 1st pitching view with the live scoreboard
  (SAN DIEGO vs SAN DIEGO, 1 R / 1 H after earlier in-game taps); nine
  further in-game frames (14,400-18,000f) are pixel-identical between
  pitches while guest activity and DMA keep advancing (a waiting pose,
  not a freeze), zero exceptions. Observations to classify against
  Fusion gameplay: the team-select list renders black with only the
  ESPN watermark, "SONY IMAGESOFT" is overlapped by the ESPN/TOP 1ST
  overlay, and the lineup headers are cramped. Fusion boot capture
  matches (SONY IMAGESOFT logo). Pitch/swing button mapping was not
  isolated.
- ESPN Sunday Night NFL (verified dump, `cb4dcf1b...`, GM T-093046-00
  region U, registered as `GameId::EspnSundayNightNfl`) analysis
  COMPLETE; the pre-game flow (setup, options, coin call 1 with P1 B
  tails, the P2 call sequence required for coin call 2, SportsCenter
  and team-comparison pages, deep-kick A, kick B) reaches the live
  kickoff return around midfield: game clock 15:00->14:54 (play clock
  :40) in pause, Down moves the controlled Lions coverage player vs
  the identical-input baseline, Start pauses; zero exceptions. Fusion
  boot capture matches (licence screen). The no-input attract field
  rendered grey/static-speckled vs solid green on the scripted play
  path (unclassified); later gameplay not validated.
- Ex-Mutants (verified dump, `7826a95a...`, GM MK-1074-00 region U)
  -- **known issue, not registered**: boots through SEGA and the
  Malibu Interactive Presents logo (~360-400f) and fades to a solid
  white screen that is bit-identical from ~420f through 15,000f under
  no input and all tested input (Start/A/B/C/directions, taps and
  holds): CRAM all `$1FF` and frozen, VDP/RAM counters frozen, while
  the 68k main loop keeps running the sprite-table clear at `$0098C6`
  and Z80/DMA keep running; zero exceptions. The post-logo
  fade-in/palette step never progresses in our emulator, while the
  Kega Fusion 3.64 boot capture shows the red city title art by 12s, so
  this is an open emulator defect to investigate (the 15,000f run stays
  at PC `$0098C6`).
- Lotus II RECS (verified dump, `7bf533fd...`, GM T-50746-00 region
  EUJ, registered as `GameId::LotusIIRecs`) analysis COMPLETE; boots
  through long loading/title -> SELECT A CAR (Esprit Turbo SE) ->
  dash/stereo screen (Start) -> NEXT RACE ("BURUVUHAA-45, Level 1 -
  Race 01 of 07, 05 laps of 3.008 KM") into player race control:
  B accelerates (098 km/h, score counting), A brakes to 000 km/h with
  an empty rev bar, Right/Left steer visibly (angled rear view, track
  swing), Start advances screens; an extended B-only run reaches RACE
  RESULTS (76810) and returns to the responsive dashboard menu; zero
  exceptions. The flat tan band above the sky in straight shots behaves
  like horizon/dune parallax; no corrupt tiles observed. Fusion boot
  capture matches (GREMLIN logo).
- Madden NFL '94 (verified dump, `a3174723...`, GM T-50676-00 region
  UEJ, header checksum mismatch in the dump, registered as
  `GameId::MaddenNfl94`) analysis INCOMPLETE (32 unsupported data
  sites never executed). The Start chain through credits/Game
  Setup/Sega Controls/coin toss/pause+resume reaches the live kickoff
  return ("59 YARD KICK RETURN #80 FOR 12 YARDS" banner over moving
  players) and the defensive play-call screen (Cowboys/Bills, 4-4/
  NICKEL/GOAL LINE/SPECIAL TEAMS cards) into the live field with the
  clock at 4:40 (BUF 0 - DAL 3), zero exceptions. Before defect 64 the
  queue-pointer drift derailed this exact point into full-screen static
  (64K-word zero DMA at block `$01C38A`, PC `$01C500`). Fusion boot
  capture matches (High Score logo). Full game flow not validated.
- Madden NFL '95 (verified dump, `a2481c50...`, GM T-50926-00 region
  JUE, registered as `GameId::MaddenNfl95`) analysis INCOMPLETE (34
  unsupported data sites never executed). Boots through credits/Game
  Setup/Sega Controls/Madden booth menu/coin toss; C confirms Receive
  (A confirms Kick) and the kickoff formation loads into the live
  kickoff play (field, players, POWER/DIRECTION kick meter, controlled
  returner #18), zero exceptions. Before defect 64 the coin-toss
  confirm froze permanently black (64K-word zero DMA from ROM 0 to
  VRAM 0 every frame; VRAM overwritten with code bytes, CRAM zero;
  PC `$017B7C` in the DMA-busy poll). Fusion boot capture matches
  (High Score logo). Scrimmage play beyond the kickoff was not
  validated in this pass.
- Madden NFL '96 (verified dump, `ad99068c...`, GM T-172076-00 region
  F, registered as `GameId::MaddenNfl96`) analysis INCOMPLETE (49
  unsupported data sites never executed). Boots through
  credits/Game Setup/pregame menu/coin toss into the kickoff formation
  and live scrimmage play ("3 YARD RUN BY #20 N.MEANS." banner over
  the players on the field at 6000f), and the extended script's pause
  menu (Resume Game / Replay-Normal / Replay-Reverse) is reached over
  the live field at 9000f; zero exceptions. Before defect 64 the idle
  formation decayed to full-screen noise (36.8 MB DMA explosion by
  4800f) and A/B exited to attract. Fusion boot capture matches (Madden
  NFL 96 splash). Full game flow not validated.
- Madden NFL '97 (verified dump, `211134ca...`, GM T-172136-00 region
  F, registered as `GameId::MaddenNfl97`) analysis INCOMPLETE (10
  unsupported data sites never executed). Boots through the title (New
  Game) -> pregame Start Game -> Controller Setup (Steelers vs Cowboys)
  -> coin toss -> kickoff return ("57 YARD KICK. RETURN BY #36 D.ROSS
  FOR A 16 YARD GAIN.") into live scrimmage play: teams lined up at
  midfield, then the Cowboys 2nd & 6 play-call screen at ball on 48
  with the game clock 4:22->4:19 and play clock 39->36 ticking; zero
  exceptions/glitches. Fusion boot capture matches (white boot flash
  at 12s; ours reaches menus/play). Later game flow not validated.
- Madden NFL '98 (verified dump, `736dd880...`, GM T-172196-00 region
  U, header checksum mismatch in the dump, registered as
  `GameId::MaddenNfl98`) analysis INCOMPLETE (9 unsupported data sites
  never executed). Boots through the SETUP/PLAY NOW/SINGLE menus
  (A/Start/C) -> TEAM SELECT (Packers vs Patriots) -> JOYPADS -> START
  GAME -> offensive play-select (1st & 10 at the 30, QTR 4:53, play
  clock 21) and live snaps: mid-play tackle pile at 9900f, next
  play-select with the ball at the 40 and time 4:44, and the bundled
  control probe produced "RUN BY #28 C. MARTIN FOR A 2 YARD GAIN" vs
  the no-input baseline; sustained to a 3rd-and-goal pre-snap at
  18,000f with zero exceptions/glitches. Fusion boot capture matches
  (THQ logo). Later game flow not validated.
- Tecmo Cup Football (verified dump, `e0e299b9...`, T-61013-00 region
  J, header checksum FFFF vs computed 0E1C in the dump, registered as
  `GameId::TecmoCupFootball`) analysis COMPLETE; boots through title
  (Start) -> NATIONAL TOURNAMENT splash (C) -> pre-match meeting menu
  (B toggles the menu; Down x2 then C selects KICK OFF) -> kickoff
  (1ST 30:00) -> open play and the first battle encounter: Direction+C
  battle commands (Right+C Shot menu, Down+C One Two) execute the move
  and advance the match clock 28:40->28:00 and the mini-pitch ball;
  zero fault exceptions (the Line-F vector-11 trap flood is the game's
  own engine idiom and is handled without hangs). Battle close-up
  sprites are static by design while the clock/minimap animate. Fusion
  boot capture matches (black boot). Later matches not validated.
- Tecmo Super Bowl (verified dump, `fc6cbb84...`, GM T-36023-00 region
  J, registered as `GameId::TecmoSuperBowl`) analysis COMPLETE; the
  Season route (title -> TEAM CONTROL (B backs out, A sets MAN) ->
  GAME START -> coin toss RETURN via A -> play select: Up+B selects a
  run play, A snaps) reaches live play: 1st & 10 play diagrams at
  4:49, then after the snap 2nd & 19 with the game clock 4:40->4:32
  and down/distance advancing; the all-SKP season route auto-sims to a
  final newspaper; zero fault exceptions (the vector 35/TRAP #3 flood
  is the library's own). Fusion boot capture matches (Tecmo logo).
  Known issues: P1 kicking-side kickoff formation never advances
  (receiving side works through the CPU kick), and the preseason setup
  box advance was not found (bypassed via Season). Battery SRAM
  declared (`$F8`, `$200001-$203FFF`), no save round-trip; later
  game-flow not validated.
- Tecmo Super Bowl III Final Edition (verified dump, `18b1f58c...`,
  GM T-36066-00 region F, registered as
  `GameId::TecmoSuperBowlIIIFinalEdition`) analysis COMPLETE; the
  MAN-vs-COM route (alternating Start/C 15f taps, A confirms GAME
  START, coin toss defaults) reaches the post-kickoff playbook screen
  (1st & 10, ball on 18; timeout menu and Jim Kelly stats card open;
  Right->SELECT then B cancels) while a COM-vs-COM run proves live
  play: touchdown scored, extra-point screen with the clock at 4:08
  (from 5:00) and the next kickoff formation; the vector 35/TRAP #3
  flood is the library's own and there are zero faults/glitches.
  Known issues: no tested A/B/C/D-pad combo selected a MAN play to snap
  the ball (the playbook pre-snap is the deepest MAN state), and the
  second kickoff waits for input. Battery SRAM declared (`$F8`,
  `$200001-$20FFFF`), not exercised. Fusion boot capture matches
  (NFLPA copyright text).
- Tecmo Super Hockey (verified dump, `2894d057...`, GM T-36036-00
  region U, registered as `GameId::TecmoSuperHockey`) was blocked at
  boot (black screen, VDP frame stuck at 10, vector-4 loop) by defect
  63: its vectors store the vector number in the top byte (`$1E000802`
  for VInt) and rely on the 24-bit truncation to `$000802`. After the
  vector-PC mask fix it boots stock through TECMO/Super Hockey,
  control menu (PRESEASON), division/team selects (BOSTON vs BUFFALO),
  the PRE SEASON card and faceoff into live 1P-vs-CPU hockey (faceoff
  dropped, players moving, seen at 28,800f), zero exceptions. Fusion
  boot capture matches (licence screen). Later game flow not validated.
- Tecmo Super NBA Basketball (verified dump, `e9e378c6...`, GM
  T-36026-00 region JUE, registered as `GameId::TecmoSuperNbaBasketball`)
  analysis COMPLETE; after defect 63 canonicalized its input-handler PCs
  (`MOVEA.L 0(A2,D1.W),A2` loads `$0203562E` then `JSR (A2)`) it boots
  through the looping intro slideshow, START GAME title and mode menu:
  C/Menu navigation (PRESEASON, TEAM/division selects, pause/resume)
  reaches live court play (Knicks vs 76ers, clock 03:14, players
  moving), zero exceptions. Before the fix the first menu input faulted
  on vector 4 and froze the VDP frame counter at 8301 while the menu
  stayed on screen. Fusion boot capture matches (NBA licence screen).
  Later game flow not validated.
- Tecmo World Cup '93 (verified dump, `6952313c...`, GM T-44016 region
  JU, 256 KiB, registered as `GameId::TecmoWorldCup93`) boots through
  title (Start: 1P PLAY) -> TEAM SELECT 1P (C confirms; D-pad Right
  moved ALGERIA->ARGENTINA) -> FORMATION SELECT (C) -> ALG vs HOL
  versus screen -> live match: First Half, score ALG 0-0 HOL, players
  around the penalty area, camera scrolling under a 600f Right hold,
  match clock changing 43:45->38:45; zero exceptions. Static analysis
  reports one undecodable MOVEQ at `$000548` (INCOMPLETE) with no
  runtime effect. Fusion boot capture matches (Tecmo World Cup logo).
  HUD: the scrolling hoardings overlap the "1ST/FIRST HALF" text, the
  top score/clock row is partly covered at some camera positions, and
  a thin grey line appears in the top strip at 7200f -- a tile-overlay
  family candidate awaiting a Fusion gameplay comparison. In-match
  control support is not conclusively isolated.
- Teitoku no Ketsudan (verified dump, `99ad50ef...`, GM T-76073-00
  region J, header checksum 000B vs computed 8754, registered as
  `GameId::TeitokuNoKetsudan` -- the Japanese P.T.O., distinct from the
  registered US `PacificTheaterOfOperations`) analysis COMPLETE; Start
  skips the cinematic to the title, C confirms New Game / scenario /
  force / briefing / budget, Up increments numeric fields (1 player,
  Japan, difficulty 10), budget Left moves the 10 points to Fuel, the
  20-officer ability-set screens reroll with C and accept with Left,
  and the flow reaches the main operational map (1941-11-01 12:00,
  1st Fleet/Akagi panel), the commander dispatch list and the
  operations-conference proposal to the goal-specification Pacific map
  where D-pad Right moves the cursor +150 units/tap, zero
  exceptions/glitches. A on the empty goal map only opens the
  recall-data slot menu (A/C/Start inert on empty slots) -- the same
  goal-confirmation limitation as the US PTO dump. Battery SRAM
  declared (`$F8`, `$200001-$20FFFF`), not exercised. Fusion boot
  capture matches (KOEI PRESENTS).
- Audio band balance has been compared with a Kega Fusion 3.64 capture of the
  Round 1 music (~1 dB from 20 Hz to 9 kHz, ~3 dB excess in 9-20 kHz), but the
  timbre is approximate (no LFO, SSG-EG or native-rate decimation) and per-frame
  waveforms do not match.
- Automated play (scripted `Start`/`Right`/attack/jump plus the walk-through-walls
  and 99-lives diagnostic patches) reaches the Round 1-2 waterfall cavern but not
  its end: the bot falls into the water and the section restarts from its
  checkpoint, and it cannot defeat the mid-boss in the lava cavern. Gameplay past
  that point is validated by replaying a human-recorded input movie
  (`Release\input_movie.bin`, `retrotool MD_MOVIE=`).
- Playable and confirmed in game: title → OPTIONS → Round 1 forest → lava cavern →
  Round 1-2 waterfall cavern → Round 1 boss (attacking it no longer resets the
  game; the recorded session ends at the boss with 12500 points and the fight
  continuing).
- Not yet validated: rounds 2-8, round-clear/continue flow, ending sequence and
  a full soundtrack comparison.

- Altered Beast (verified dump, `cbe8baea...`, GM 00054002-02 region JU,
  registered in `megadrive/game_id` as `GameId::AlteredBeast`) boots through the
  title/attract into Round 1 Stage 1: Right/Left/Down movement, A jump,
  B attack and Start pause are verified by same-frame baseline diffs, the
  YM2612 music runs, JIT and reference interpreter match (0.00% pixel
  difference), zero exceptions to 20000f, and static analysis is COMPLETE
  (0 unsupported). Later rounds not yet validated.
  Script: `600:128:3,700:8:1000,1800:16:8,2200:64:8`.
- Art Alive (verified dump, `6c26ba92...`, GM MK-1703-00 region U, registered
  in `megadrive/game_id` as `GameId::ArtAlive`) boots to the title, then the
  canvas: B opens the Toolbox (colour/tool pick), A draws strokes, C cycles
  tool speed; the drawn canvas and Toolbox navigation were verified.
  Analysis COMPLETE, zero exceptions. Script:
  `400:64:10,600:128:10,700:2:5,800:16:10,900:128:10,1000:64:10,1050:8:90,1150:2:60,1250:4:90,1350:1:60`.
- Barbie Vacation Adventure (verified dump, `d4e11036...`, GM T-112066-00
  region U, registered in `megadrive/game_id` as
  `GameId::BarbieVacationAdventure`) boots through the title/attract menu
  (Start) and A enters the first controllable scene (Barbie's bedroom):
  D-pad walking with doorway room transitions and the description line
  updating, A drives interactions, carried to 20000f. Analysis COMPLETE
  (0 unsupported), zero exceptions/glitches. The vacation minigames were not
  reached; B/C/Start have no visible effect in the bedroom.
- Chiki Chiki Boys (verified dump, `721e42c6...`, GM MK-1075-00 region U,
  registered in `megadrive/game_id` as `GameId::ChikiChikiBoys`) boots through
  the title/name entry/1P screen into the Stage 1 intro and gameplay after
  defect 65: a 20-frame Right hold moves the player and starts the camera
  scroll (HUD unchanged), A changes the player sprite state, and the earlier
  1P-menu dead end was the Z80 VBlank gating, not a game gate. Static
  analysis INCOMPLETE (one LINE-F data site in the static path never
  executed). Script:
  `7000:128:6,7600:64:6,8000:128:6,8600:64:6,9200:128:6,12500:128:6,14500:128:6`.
- Clue (verified dump, `baaab3f1...`, GM T-89016-00 region U, registered in
  `megadrive/game_id` as `GameId::Clue`) boots to the title, then the menu
  (Start), the illustrated intro chain (A) into in-mansion walking (Down
  moves the sprite) and the detective board (Down moves the cursor, A
  opens/advances notebook pages). Analysis INCOMPLETE (one unsupported
  jump-table data site at `$05E42A`, never executed), zero
  exceptions/freezes. Scripts: board `12000:128:30`; intro chain
  `3600:128:30` + A pulses.

- After Burner II (verified dump, `f68818ae...`, GM MK-1104-00 region U,
  registered in `megadrive/game_id` as `GameId::AfterBurner2`) boots through
  the title and attract into Stage 1: Start at 500/1300 launches from the
  carrier (HUD by 1310, airborne ~1620); finishes Stage 1 and reaches the
  Stage 2 desert by frame 5000. Controls verified against a same-frame
  baseline at frame 1900: Up/Down climb/dive (23,303/25,797 px diff),
  Left/Right bank/roll (34,894/35,287 px), A FAST extends the speed gauge,
  B missile launches with supply 50->49, C SLOW shortens the gauge, Start
  pauses (`PAUSE!!` overlay, 3966 px). Static analysis COMPLETE (0
  unsupported); zero CPU faults (only intentional `TRAP #0` calls at
  `$000840/$00095C/$006712/$006732`); YM2612 six channels active; defect 68
  removed the PSG period-0 22 kHz buzz (WAV now 109 Hz fundamental, no
  clicks/dropped samples); JIT vs interpreter at frame 1900 is 0 pixels and
  64 KiB RAM byte-identical. Fusion title/Stage 1 captures match. Later
  stages not yet validated. Script:
  `500:128:5,1300:128:10,1620:8:90,1720:1:50,1800:64:100,1950:16:20,2020:32:120`.
- Atomic Runner (verified dump, `03cf042e...`, GM T-13073-00 region J,
  registered in `megadrive/game_id` as `GameId::AtomicRunner`) boots through
  Data East/title and two Start presses into the Stage 1 intro; the first
  controllable frame is ~3580. Controls verified at frame 3630: Right/Left
  move/turn (418/472 px diffs), Down crouches/retreats (454 px), A jumps
  and B fires a projectile (score rises to 200/600). Static analysis
  COMPLETE (0 unsupported); zero exceptions through 6600f (idle death ->
  GET READY -> CONTINUE countdown is normal); audio YM+FM active; JIT and
  interpreter are pixel-identical at frame 3630 (0 px). Fusion title/Stage 1
  captures match. Script: `1600:128:5,3200:128:5,3600:16:600`. Later stages
  not yet validated.
- Bahamut Senki (verified dump, `f362b3cf...`, GM 00004521-00 region J;
  the dump's stored header checksum differs from computed F6F2 but the game
  boots normally, registered in `megadrive/game_id` as
  `GameId::BahamutSenki`) is a Japanese strategy title: Start taps skip the
  opening narration and navigate rule/scenario/lord/character/difficulty
  screens to the first controllable strategy map by frames 7000-7600
  (validated at frame 9000: `第1ターン 政策`, ruler `ジーク 65P`, command
  list 情報/外交/策略/委任/機能/終了). Controls verified at frame 9000: C
  opens/highlights the command menu (diff 7572 px, bbox `(3,4)-(315,103)`),
  Down moves the highlight (612 px `(272,4)-(315,103)` relative to the open
  menu), C on 機能 opens its submenu (8038 px vs an A control at 10000), and
  外交 opens its own submenu. Static analysis INCOMPLETE (6 unsupported
  `invalid PEA source` sites, all inline data words skipped by adjacent
  branches and never executed); zero exceptions; audio active (all six FM
  channels + PSG); JIT vs interpreter at frame 9000 is 0 pixels with
  identical CPU state/CRAM/VRAM/RAM. Fusion boot/map captures match. Deeper
  turns/battles not yet validated. Base script `S`:
  `60:128:20,180:128:20,300:128:20,420:128:20,540:128:20,1000:2:10,1200:64:10,2400:64:10,3200:64:10,4000:64:10,4800:64:10,5600:64:10,6800:64:10`
  (menu checks append e.g. `,8000:32:5`).
- Battle Mania (verified dump, `246e0a8d...`, GM T-23013-00 region U,
  registered in `megadrive/game_id` as `GameId::BattleMania`) boots through
  the title (Start at 2450), story/garage dialogue advanced by B pulses
  every 25 frames through 5195, and the GET READY intro into Stage 1
  (side-scrolling city street, live by ~6600, validated at frame 7000).
  Controls verified at frame 7000: Right moves Maria/partner and scrolls
  the camera (2604 px diff), A charge shows `CHARGIN'` and depletes the
  gauge (1173 px), B fires and destroys an enemy raising score
  `1P-000000` -> `1P-001300` (1906 px). Static analysis INCOMPLETE (3
  unsupported sites `$005CE8/$019ECA/$00056A`, never executed); zero
  exceptions across 42 runs; audio YM2612/DAC active; JIT and interpreter
  pixel-identical at frame 7000. Fusion title/Stage 1 captures match.
  Script: Start `2450:128:4` + `{2520..5195 step 25}:16:3`. Later stages not
  yet validated.
- Beauty and the Beast: Roar of the Beast (verified dump, `ea1cb1e2...`,
  GM T-15116-00 region U, registered in `megadrive/game_id` as
  `GameId::BeautyAndTheBeast`) boots through the title/menu/prologue into
  Beast's castle hallway (~frame 5900, validated at frame 6500 with HUD and
  ghost enemy active). Controls verified at frame 6500: Right walks/scrolls
  (43,248 px diff, 60.3% of the frame), B jumps (4,095 px, bbox
  `(17,34)-(84,202)`), A attacks (2,518 px `(17,139)-(79,200)`), C roars
  (2,754 px, HUD resource decrements 3->2). Static analysis COMPLETE (0
  unsupported); zero exceptions to 12000f (idle reaches the normal
  RESTART GAME / CONTINUE screen); audio active on all six FM channels;
  JIT vs interpreter at frame 6500 is 0 pixels. The title menu's
  `CONFIGURE A` / `A ATTACK` text overlap observed in our capture matches
  the game's own layout in Fusion, as do its prologue pages and the castle
  hallway gameplay (Fusion must be set to USA country for this ROM; the
  European setting stops at the NTSC-region notice). Script:
  `1500:128:3,1900:128:3,3000:128:3,3800:128:3,4600:128:3,5400:128:3`.
  Later areas not yet validated.
- Davis Cup World Tour Tennis (verified dump, `c0e6cf15...`, GM T-48206-00
  region UJE, registered in `megadrive/game_id` as `GameId::DavisCupTennis`)
  boots through the title/main menu/player-select/match setup into the first
  playable match (visible at frame 1800, validated at frame 2200 with A
  serving). Controls verified at frames 1800/2200: D-pad moves the player
  and scrolls the court (Right/Left 20,154/1,064 px pre-serve and
  21,795/20,751 px during the point; Up/Down 799/855 px), Start opens the
  pause menu, A tosses/serves, and the idle serve timer counts down to
  `OUT OF TIME` with normal CPU point progression. Static analysis
  INCOMPLETE (1 unsupported site `$000202` in the unused vector `$3C`
  data, never executed); zero runtime exceptions through 3000f; audio
  active (YM2612 + DAC); JIT vs interpreter at frame 2200 is 0 pixels with
  all 65,536 WRAM bytes and CPU state identical. Fusion title/match captures
  match. Script: `800:128:6,1000:128:6,1300:128:6,2000:64:3,2015:64:3`.
  Later matches/tournament not yet validated.
- Dick Tracy (verified dump, `75897437...`, GM 00001014-00 region JUE,
  registered in `megadrive/game_id` as `GameId::DickTracy`) boots through the
  title menu (Start at 700), two intro comic panels (Start at 2100/2400)
  and loads Stage 1-A outside the police station by frame 3200 (validated
  at frame 3400: `SCORE 0`, `STAGE 1-A`, lives x2, timer counting 3:58;
  extended run raises SCORE to 600). Controls verified at frame 3400:
  Right walks/scrolls the street bringing enemies on screen (43,088 px),
  Left walks to the edge (2,176 px), Down crouches (1,191 px), B jumps
  (2,056 px), A fires the handgun (895 px), Start pauses (356 px); Up/C had
  no effect in this window. Defect 66 fixed the duplicated HUD when
  hscroll != 0 (previously `SCORE`/`STAGE 1-A` overlapped with their shifted
  plane-A alias); the fixed HUD matches Fusion's clean scrolling HUD.
  Static analysis COMPLETE (0 unsupported); zero exceptions; audio active
  (YM2612/DAC + PSG); JIT vs interpreter at frame 3400 is 0 pixels and
  0/65,536 RAM bytes different. Script:
  `700:128:5,2100:128:5,2400:128:5,2800:128:5`. Later stages not yet
  validated.
- EA Sports 2-in-1 (verified dump, `35bbd217...`, GM T-50536-50 region E,
  registered in `megadrive/game_id` as `GameId::EaSports2In1`) is a 1 MiB
  multicart with a boot selector: A selects EA Hockey, B selects John
  Madden Football, Start is ignored. EA Hockey boots through title/lineup
  into the Sweden vs Soviet Union match (face-off ~6600, live gameplay by
  6800: D-pad skates/tracks the camera, B/C shoot/check, scoreboard clock
  counts down; script `450:64:6,2600:128:6,3600:128:6`). John Madden
  Football boots through title/setup/scouting report/kickoff/play-call,
  C at 6000 snaps the ball and live play runs; a Right hold changes the
  result from `2ND 10 @18` to `2ND 7 @11` (18,554 px diff; script
  `450:16:6,2600:128:6,3000:128:4,3200:128:4,3400:128:4,3600:128:4,3800:128:4,4000:128:4,5050:32:4,5200:64:4,5600:32:4,6000:32:4,6050:8:450`).
  Static analysis INCOMPLETE (27 unsupported/invalid sites, 2 blocks not
  generated, none executed); zero exceptions; audio active in both games;
  defect 67 made EA Hockey JIT/interpreter identical (0 pixels at frame
  6800; Madden already 0 pixels at 6500). Fusion title/selector/gameplay
  captures match. Later matches not yet validated.
- Mick and Mack as the Global Gladiators (verified dump, `be46c86a...`,
  GM T-70066-00 region U, registered in `megadrive/game_id` as
  `GameId::MickAndMack`) boots through SEGA/Virgin/title/attract; Start at
  600 fades into the Stage 1 jungle (~680, fully visible 760). Controls
  verified at frame 960: Right runs and scrolls the camera (37,821 px
  including playfield 36,959 px), B shoots with pose change and projectile
  (690 px), C jumps (29,201 px); A had no effect in the tested window; HUD
  timer counts down and the energy bar stays intact. Static analysis
  COMPLETE (0 unsupported); zero exceptions; audio active (YM2612/DAC/PSG);
  JIT vs interpreter at frames 700/900 is 0 pixels with identical
  CPU/VDP/VRAM/RAM. Fusion title/Stage 1 captures match. Script:
  `600:128:6` (+ probes `760:8:200`, `805:16:10`, `805:32:10`). Later
  stages not yet validated.
- Raiden Trad (verified dump, `35c0b22f...`, GM T-22043-03 region JU,
  registered in `megadrive/game_id` as `GameId::RaidenTrad`) boots through
  title/attract; Start at 320 opens START/OPTIONS, Start at 430 starts 1P,
  the airbase takeoff runs ~500-850 and Stage 1 is controllable from ~850.
  Controls verified at frame 1000: D-pad moves the ship (Right/Left/Up/Down
  diffs 648/649/659/585 px); A/C fire shots; at frame 1100 Right+B moved the
  ship, dropped a bomb (3->2) and raised score to 150 (9697 px diff).
  Static analysis COMPLETE (0 unsupported); zero exceptions; audio active
  (YM2612 key-ons + PSG); `diffboot 1500` no divergence and interpreter at
  frame 1050 is byte-identical to JIT (0 px). Fusion title/gameplay captures
  match. Script: `320:128:5,430:128:5` (+ probes `900:8:200,950:16:200`).
  Later stages not yet validated.
- Animaniacs (verified dump, `31fbf9d4...`, GM T-95176-00 region UJ,
  registered in `megadrive/game_id` as `GameId::Animaniacs`) boots through the
  legal/SEGA/Konami logos, intro story panels and water tower into the first
  controllable Warner Bros. Studios Lot tutorial street by frame 8800
  (validated at frame 10300 with HUD face, star counter, brick wall/studio
  door/backdrop). Controls verified at frame 10300: Left walks and scrolls
  the camera (48,605 px diff), B+Right jumps in place (1,801 px), Right
  against the wall gives walking-in-place (613 px), A attacks (503 px), C
  switches the active sibling and HUD portrait (Yakko -> Wakko, 2,339 px),
  and a jump at frame 9620 puts all three siblings airborne (2,181 px). The
  HUD clock counts down normally in both engines. Static analysis INCOMPLETE
  (3 unsupported `reserved EA mode 7 register` sites `$013A9E/$0005B6/$013DB4`,
  recursive-descent data never executed; 2 blocks ungenerated); zero
  exceptions through 13000f; audio active (YM2612 all six channels + DAC +
  PSG); `diffboot 3000` no divergence, blockdiff frames 8200-9599 and
  9600-10300 identical with the input script, and interpreter at frame 9620
  is pixel-identical to JIT. Fusion boot/intro/Studios Lot captures match.
  Later stages not yet validated. Script:
  `4400:128:5,8250:16:10,8320:8:800`.
- Arcus Odyssey (verified dump, `3a2086b7...`, GM T-32053-00 region U,
  registered in `megadrive/game_id` as `GameId::ArcusOdyssey`) boots through
  the intro/cliff story and character select into the Act 1 ("Leaty's
  Power") top-down temple stage by frame ~800 (character select at 600,
  stage card 660, black fade/load 700-720, unpaused at 800; validated at
  frames 960 and 1500 with `1P-000000`/health/`M 00` HUD). Controls verified
  at frame 960: Right/Left/Up walk (899/899/876 px diffs), Down walks down
  and scrolls the playfield/camera with the HUD fixed (43,324 px), A held
  opens the M.P magic/weapon menu (9,965 px), C starts the attack animation
  (254 px at 850); B had no observable effect for the default character.
  Static analysis COMPLETE (0 unsupported); zero exceptions; audio active
  (YM2612 six channels + DAC + PSG, 0 clicks/dropped); JIT vs interpreter is
  identical across frame-diff frames 800-959 with the input script and
  blockdiff frame 950 with Right held. Fusion title/ACT1 card/Act 1 gameplay
  captures match. Later acts not yet validated. Script:
  `420:128:4,480:128:4,540:128:4,600:128:4,660:128:4,720:128:4`.
- Ecco the Dolphin (verified dump, `48b28052...`, GM MK-1042-00 region U,
  registered in `megadrive/game_id` as `GameId::EccoTheDolphin`) boots through
  the SEGA logo/ocean intro/title, accepts Start at 2400 into the submerged
  start cavern, and holding Right from 2900 exits into Home Bay by ~3400
  (baseline validated at frame 4000 near the cliff/island at the surface).
  Controls verified at frame 4000: Up/Down/Left/Right swim (67,730/66,174/
  68,480/50,427 px diffs), B charge (52,255 px), C speed (52,217 px), A
  sonar tap produces the sonar arc (822 px at frame 3510), and holding A
  opens Ecco's circular Map overlay by frame 3600-3700. Static analysis
  INCOMPLETE (1 unsupported site `$066414`, jump-table data after the
  computed `JMP $00066410(PC,D0.1)`, never executed); zero fault exceptions
  (the 3,733 logged `vector=32 pc=$FFFF02` entries are the game's intentional
  TRAP #0 calls through the RAM stub `$FFFF00` with handler `RTE` at
  `$000302`); audio active on all six FM channels; `diffboot 1200` no
  divergence, blockdiff frame 3400 identical, frame-diff 3500-3600 with Up
  held identical, and the frame-3700 map JIT==interpreter. Fusion
  title/ocean/Home Bay captures match. Later levels not yet validated.
  Script: `2400:128:8,2900:8:200`.
- Zombies Ate My Neighbors (verified dump, `b575e4e1...`, GM T-95086-00
  region U, header domestic `ZOMBIES ATE MY NEIGHBOURS` and dump checksum
  mismatch, registered in `megadrive/game_id` as
  `GameId::ZombiesAteMyNeighbors`) boots through Konami logo/title/player
  select (two Start presses) into the Level 1 "Zombie Panic" title card at
  3200 and live top-down neighborhood gameplay by 3800 (validated at frame
  4100 with hero/zombies/HUD). Controls verified at frame 4100: Right walks
  right and scrolls the camera/background with HUD fixed (32,337 px diff),
  B fires with ammo dropping 150 -> 137 and HUD/firing pose change (263 px),
  Right+B combines both (32,410 px). Static analysis COMPLETE (0
  unsupported); zero guest exceptions; audio active (YM2612 all six
  channels); blockdiff at frame 4100 with scripted input is identical and
  `diffboot 4000` no divergence. Fusion title/player-select/title-card/
  gameplay captures match (Fusion must be set to USA country for this ROM;
  the default European/Japanese setting stays at the Konami logo). Later
  levels not yet validated. Script:
  `1800:128:5,2500:128:5,3950:24:200`.
- F1 World Championship (verified dump, `e6536179...`, GM T-88146-50 region
  E/PAL, registered in `megadrive/game_id` as `GameId::F1WorldChampionship`)
  boots through title/main menu/Championship One Player/controls card/
  constructor/driver/name/track order/Brazil info/garage into the Brazilian
  GP (Interlagos) Round 1 LAP 1 race (grid ~8300, race ~8800-9000, validated
  at frame 9200). Controls verified at frame 9200: baseline rolls at
  011 km/h; A accelerates (125 km/h, 15,239 px diff), C gives 112 km/h
  (16,419 px), B holds the car on the grid at 000 km/h (8,192 px), Left/
  Right steer (11,792/6,363 px, 12,851 px Left-vs-Right), Up/Down are
  identical under the default AUTO gearbox. Static analysis COMPLETE (0
  unsupported); zero exceptions; audio active (peak 20,628, RMS 3414.7,
  YM2612 key-ons/DAC/PSG, 0 dropped); the PAL header maps to export PAL
  version `0xC0` and boots with no region halt; JIT vs interpreter at frame 9200 is a
  0-pixel diff and frame-diff 1..9200 reports identical CPU/RAM every frame.
  Fusion title/garage/cockpit race captures (with repeated A needed to clear
  the name-entry poll) match. Later rounds not yet validated. Script:
  `2000:128:3,2400:64:3,2800:64:3,3500:64:3,4000:64:3,5600:128:3,6200:64:3,7000:64:3,7800:64:3`.
- F-15 Strike Eagle II (verified dump, `fe33a55e...`, GM T-104036-03 region
  U, registered in `megadrive/game_id` as `GameId::F15StrikeEagleII`) boots
  through title/name entry/pilot ROOKIE/weapon selection/mission LIBYA
  briefing/target map into the first cockpit at ~frame 4300 (validated at
  frame 5000). Defects 69 and 70 were found and fixed: copy-DMA is now
  byte-granular (removing the alternating clean/corrupt page-flip cockpit)
  and JIT MOVEM loads with the base register in the mask keep the original
  effective address (restoring the title/name-entry bitmap text that the
  interpreter already rendered; cache version 23). Controls in the cockpit
  verified by same-frame baseline diffs at frame 5000 (inputs held from
  frame 4300): Up opens/toggles the mission map/score view (66,747 px diff),
  Down changes the view/horizon (29,837 px), Left/Right bank the horizon
  (10,968/28,900 px), A/B/C alter the HUD target/weapon panes
  (1,251/3,071/1,418 px) and Start opens the `PLEASE SELECT` controller/pause
  menu (64,459 px). Static analysis COMPLETE (0 unsupported); zero exceptions;
  audio active (YM2612 all six channels + DAC: peak 14,801, RMS 1365.9,
  key-ons 1,837, 0 dropped); JIT and interpreter are pixel-identical at
  cockpit frame 5000 (0 px) and identical through the boot decompressor
  (blockdiff frame 293); Fusion (USA country) title/menu/cockpit captures
  match. Later missiles/missions not yet validated. Script:
  `1250:128:5,1400:64:5,1800:64:5,2300:64:5,3000:64:5,3500:128:5,4000:128:5`.
- Fatal Fury 2 (verified dump, `b91a8768...`, GM T-103046-00 region UE; the
  dump's stored checksum differs from computed 0F99 but the 3 MiB image runs
  correctly including code above 2 MiB, registered in `megadrive/game_id` as
  `GameId::FatalFury2`) boots through title/menu/player select/area select
  into "THE 1ST ROUND" and FIGHT! (~frame 3600, controllable from ~3660,
  validated at 3668/3740/3900). Controls verified: A punch (2,227 px), B
  kick (3,202 px), C attack (2,042 px), Right walk (4,486 px), Down crouch
  (3,081 px), Up jump (35,284 px), and Down+B low kick shrinks the CPU life
  bar from x=184..279 to x=193..279 at frame 3740. A no-input run shows the
  CPU winning ("YOU LOST" at 6000) and the next round starting by 6500-7000,
  not a freeze. Static analysis COMPLETE (0 unsupported); zero exceptions
  across all runs; 3-button and `MD_SIX_BUTTON=1` outputs are
  pixel-identical; audio active (YM2612 music + DAC percussion, 0 clicks/0
  dropped); interpreter at 3668 is 0 pixels vs JIT and blockdiff/frame-diff
  3658-3709 is identical. Fusion title/select/fight captures match. Later
  rounds not yet validated. Script:
  `1600:128:6,1950:128:6,2500:64:6,3000:64:6,3660:8:35,3700:64:4,3725:16:4,3750:32:4,3775:8:10,3790:64:4,3820:64:4`.
- Fatal Fury (verified dump, `3616ab02...`, GM T-103016-00 region U, 1.5 MiB,
  registered in `megadrive/game_id` as `GameId::FatalFury`) boots through
  title/menu/character select/map/VS into ROUND 1/FIGHT! at Pao Pao Cafe
  (Terry vs Richard Meyer, controllable from ~3540-3600). Controls verified:
  Right moves (8,379 px at 3600), B attack (40,838 px), A attack (38,296 px),
  Start pauses (39,428 px), C is read on the bus but ignored by the game
  (0 px); map screen waits for A. Static analysis COMPLETE (0 unsupported);
  zero exceptions through 5200f; audio active on 5 FM channels + DAC/PCM
  (0 dropped, PSG 0); blockdiff frames 3600-3780 identical; the mode-select
  menu text overlap (`PRESS START BUTTON`/`King Of Fighters` retained over
  `1P/VS/OPTIONS`) was compared against Fusion and matches the game's own
  layout (`build/fusion9/ff1_menu.png`), as does the fight capture. Later
  fights not yet validated. Script:
  `1800:128:6,2100:128:6,2500:64:6,3000:64:6`.
- Revalidated existing registrations in this batch (same SHA-256 dumps from
  earlier batches): F1 Hero MD (`9918ce00...`, `GameId::NakajimaF1Hero`) —
  analysis COMPLETE, recompile 930 blocks, qualifying/race HUD reachable by
  frames 2300-2500, accelerate 0->269 km/h, brake 230->25 km/h, steer
  Left-vs-Right 8,266 px, zero exceptions, audio active, 0-pixel JIT/
  interpreter diff at race frame 3000; F1 Super License (`d7d21b3e...`,
  `GameId::NakajimaF1SuperLicense`) — analysis COMPLETE, recompile 505
  blocks, South Africa GP/Kyalami Round 1 race at 4700-5200, live launch
  with B accelerator held + fresh Up shift at 5500 (gear 0->1), steer
  Left/Right (38,022 px at 5800), A brake (19,652 px at 5950), C over-take
  0 px in the solo Test Run window (no opponents), blockdiff frame 5950
  identical, YM2612 channels 1-6 active, zero exceptions/glitches.

- Unregistered with known issues (this batch):
  - Championship Pro-Am: with defect 65 the pre-race stall no longer needs
    the VDP poke and the track/attract race sequence runs with zero
    exceptions, but no button affects it (idle and A/B/C/Up runs are
    pixel-identical at frame 6000 even with reg1 forced to `$64`; the pad
    trace shows the game polling the pad and ignoring it). Kega Fusion 3.64
    driven the same way shows the same attract sequence, so the comparison
    is inconclusive.
  - Cyborg Justice: the title menu works (1 PLAYER selectable with A,
    cursor confirmed in VRAM), but the following 1P intro/story/fight-HUD
    sequences ignore every button except Start for 70000 frames; the
    P1 fight scene plays as CPU playback. JIT and interpreter are identical
    at frame 4700 and the pad trace confirms the game reads the pad.
    Fusion comparison inconclusive.

- The Addams Family (verified dump, `674adedc...`, GM T-081236 00 region UE,
  registered as `GameId::AddamsFamily`) boots through legal/Ocean/logo screens
  and the title START GAME/PASSWORD menu (`3650:128:8`) into the Addams
  Residence exterior (~frame 3800, stable 4200) and presses Up at the door
  (`3900:1:20`) into the Hall of Stairs by 4500. Controls verified at frame
  4200: Right/Left move and scroll the playfield (35,968/36,038 px), Down
  crouches (413 px), B changes Gomez's pose (118 px), Start pauses (1,798 px);
  A/C are delivered but unused in these scenes. Hall movement Right/Left
  (25,187/25,036 px) and Up door transition (50,479 px) verified. Analysis
  COMPLETE (10,212 instructions, 0 unsupported); zero exceptions across 36
  logs; audio YM2612/DAC active (peak 11,617, RMS 1414, 0 clicks/dropped);
  diffboot 6000 no divergence, blockdiff 4500-4559 identical, interpreter
  frame 4500 0 pixels. Fusion title and in-game captures match. Later rooms
  not yet validated.
- Adventurous Boy (verified dump `89040429...`, 512 KiB unlicensed Taiwanese
  dump with the SEGA legal notice where the header normally sits, reset SP
  `$200` entry `$300`, registered as `GameId::AdventurousBoy`) boots through
  logo/title (`300:128:5`) into Stage 1 auto-scrolling shooter gameplay with
  input effective by frames 470-475 (baseline 1200). Controls verified:
  Right/Left/Up 38,514/37,019/44,454 px, Down 1,129 px, B fires 2,439 px with
  SCORE 0->1400/GOLD, Start pauses 34,557 px; A/C are stored in the pad word
  (`$FF001A/1B`) but gated by unowned special weapon/bomb items. Analysis
  COMPLETE (5,958 instructions, 946 blocks, 0 unsupported); zero exceptions
  across 91 logs; audio YM2612 all six channels + PSG active with 0 dropped;
  diffboot 700/blockdiff 1150-1209 identical, interpreter frame 1200 0
  pixels. Fusion captures match. Later stages not yet validated.
- The Adventures of Batman and Robin (verified dump, `9343edb4...`, GM
  MK-1535 -00 region JU, registered as
  `GameId::AdventuresOfBatmanAndRobin`) boots through legal/attract/title
  START/OPTIONS (`5200:128:3,5400:128:3`) and Player Select (Start confirms;
  other buttons toggle Batman/Robin) through the Batmobile/Joker screens and
  the `LEVEL ONE / HAPPY BIRTHDAY TO ME!` card into Stage 1-1 rooftop
  gameplay (~frame 6250, or ~6100 with Start confirming Player Select at
  5550). Controls verified at frames 6250-6580: Right scrolls 41,473 px,
  Left 1,497 px, Down crouches 1,019 px, A/C fire batarangs (1,406 px, score
  0->40), B jumps 1,290 px, Start pauses; port-2 Start adds Robin with the
  P2 HUD at 8500. The rotating top-right GAME OVER/PRESS START/CREDIT overlay
  is ROM behavior confirmed in a retail capture. Analysis COMPLETE (1,934
  instructions, 239 blocks); zero exceptions to 15,000 frames; audio all six
  YM2612 channels active with 0 dropped; frame-diff 6300-6799, blockdiff and
  interpreter frame 6500 identical. Fusion captures match. Later levels/2P
  not yet validated.
- The Adventures of Rocky and Bullwinkle and Friends (verified dump,
  `16ba8cc3...`, GM T-86056 00 region U, registered as
  `GameId::AdventuresOfRocky`) boots through logos/title/story menu into the
  opening Bullwinkle platformer at ~frame 3450-3500. Final script
  `2000:128:5,2250:64:3,2500:64:3,2700:64:3,2750:64:3,2800:64:3,2850:64:3,3470:8:80,3560:64:5,3600:4:100,3700:2:40,3800:128:5,3860:128:5`.
  Controls verified at frame 3600: Right walks/scrolls 25,274 px, Left
  1,835 px, Down crouches 1,588 px, A jumps 1,714 px, Start pauses 55,049 px;
  B/C are delivered (pad trace and `$FF0006` match) and alter VRAM/state but
  not visible sprites in this scene. Analysis COMPLETE (3,236 instructions,
  443 blocks); zero exceptions; audio all six FM channels + DAC + PSG active;
  diffboot 4000/blockdiff frame 3600 and interpreter frame 3600 identical
  (RAM byte-identical). Fusion captures match. Later stages not yet validated.
- Aero the Acro-Bat (verified dump, `1367c28a...`, GM T-15056 -00 region U
  with zeroed dump checksum, registered as `GameId::AeroTheAcroBat`) boots
  through title logo/menu/how-to (`1800:128:4,2100:128:4`) into the first
  stage by ~2860, controllable ~3050 (baseline 3200). Controls verified:
  Right runs/scrolls 33,459 px, Left 1,167 px, Down crouches 668 px, B jumps
  1,269 px peak, C hovers after a jump (1,223 px at 3110), Start pauses
  silently/resumes; A is delivered but gated by 0-star inventory. Analysis
  COMPLETE (392 instructions, 64 blocks); zero exceptions across 145 logs;
  audio all six FM channels + DAC active with 0 dropped; diffboot 3300,
  blockdiff/frame-diff 3050-3299 identical, interpreter frame 3200 0 pixels.
  Fusion captures match. Later stages not yet validated.
- Aero the Acro-Bat 2 (verified dump, `1665e5d6...`, GM T-15166 -00 region U,
  registered as `GameId::AeroTheAcroBat2`) boots through title/Joypad
  Config/story/`BELL CASTLE ACT 1` card
  (`1800:128:5,1900:128:5,1980:128:5,2040:128:5,2100:128:5,2160:128:5,2220:128:5`)
  into the first stage, controllable between frames 2700 and 2725 (validated
  at 3200). Controls: Right scrolls 62,948 px, Left 1,134 px, Down crouches
  849 px, B jumps 36,665 px mid-jump, C changes LOOK pose/facing 994 px,
  Start freezes the frame, Up none, A ammo-gated at 0 stars (pad delivered).
  Scripted Right+jump traversal reaches the castle interior by 4000; death/
  respawn decrements lives 3->2. Analysis COMPLETE (358 instructions, 63
  blocks); zero exceptions across 230 logs; audio all six FM channels + DAC
  + PSG active with 0 dropped; diffboot 1200/blockdiff 3100-3159 and
  interpreter frame 3200 identical. Fusion captures match. Later acts not yet
  validated.
- Air Diver (verified dump, `19a7c283...`, GM T-35026 -00 region U, registered
  as `GameId::AirDiver`) boots through briefing/stealth/cockpit attract/title
  START/OPTION and the AREA DATA map (`3900:128:5,4100:1:30,4160:128:5`)
  into the NORTH PACIFIC OCEAN cockpit mission (~frame 6000; enemy appears by
  8000). Controls verified at frame 6000: Up/Down pitch and Left/Right bank
  (3,389/6,360/5,165/5,048 px), A fires weapons (164 px), C afterburner
  (20,056 px), Start pauses/resumes (520 px on resume); B is delivered but
  has no visible effect in the tested window. Analysis COMPLETE (707
  instructions, 108 blocks, 0 unsupported); zero exceptions; audio
  YM2612/PSG/Z80 active with 0 dropped; diffboot 6000, blockdiff 5500-6000
  and interpreter frame 6000 identical. Fusion captures match. Later missions
  not yet validated.
- Alien Soldier (verified dump, `2754fa0d...`, GM G-004130-00 region U with
  dump checksum mismatch, registered as `GameId::AlienSoldier`) boots through
  story/title/Mission Set Up/Control Test
  (`500:128:5,1800:128:1,2500:64:5,2520:64:5,2540:64:5,2560:64:5,2580:64:5,2660:64:5,3000:128:1`)
  into STAGE 01 run-and-gun gameplay (~frame 3300, validated at 3320-3350).
  Controls verified: Right runs/scrolls 45,333 px, Left 2,800 px, Down
  crouches 2,037 px, B fires 5,670 px with hit effects, C jumps 2,787 px, A
  opens the weapon-select ring 1,842 px, Start pauses with PAUSED overlay
  5,976 px. Analysis COMPLETE (2,220 instructions, 400 blocks); zero
  exceptions; audio YM2612 FM + DAC active with 0 dropped (DAC transients
  noted, not a blocker); diffboot 3400/blockdiff 3300-3339/interpreter frame
  3350 identical. Fusion title/Mission Set Up captures match. Later stages not
  yet validated.
- Alien Storm (verified dump, `d96bec6f...`, MK 00001121-00 region JUE,
  registered as `GameId::AlienStorm`) boots through SEGA/title/ARCADE 1P/
  Select Player/cutscene (`700:128:4,900:128:4,1100:128:4`) into Stage 1
  street gameplay (~frame 2800, validated at 3410). Controls: Right/Left/Up/
  Down move with 1,359/1,288/1,207/2,592 px diffs, B attacks with muzzle
  flame (2,306 px), C jumps (891 px), A triggers the special beam and drains
  energy to LOW ENERGY (5,467 px), Start pauses. Analysis COMPLETE (770
  instructions, 131 blocks); zero exceptions; audio all six FM channels +
  DAC + PSG active with 0 dropped; frame-diff 2700-2800 and blockdiff frame
  3410 identical. Fusion captures match. Later stages not yet validated.
- Alisia Dragoon (verified dump, `cb4e9c98...`, GM T-45033 -00 region JU,
  registered as `GameId::AlisiaDragoon`) boots through title/story/STAGE 1
  walk-in (`3000:128:5,3200:128:5`) into controllable forest stage gameplay
  (~frame 5681, validated at 6025). Controls at 6025: Right runs/scrolls
  43,898 px, Left 2,080 px, Down crouches 1,970 px, A opens SELECT overlay
  2,786 px, B unleashes THUNDER 3,525 px, C jumps 2,660 px, Start pauses
  2,798 px; Up is unmapped in CONTROL TYPE1. Analysis COMPLETE (11,778
  instructions, 1,426 blocks); zero exceptions across 167 logs; audio all six
  FM channels + PSG active with 0 dropped; diffboot 3200/blockdiff 6000-6025
  and interpreter frame 6025 identical. Fusion captures match. Later stages
  not yet validated.
- Ambition of Caesar (verified dump, `667b2dc4...`, GM T-22033 -00 region J,
  registered as `GameId::AmbitionOfCaesar`) boots through title popup and
  intro narration into the strategic world map (~frame 3800) and A opens the
  tactical battle map (~frame 4300, validated at 4400-4800). Controls: map
  cursor moves (world Right 133 px; tactical Right/Down 138/146 px), A opens
  the Options popup (6,505 px), Down moves the highlight (1,425 px), item 1
  returns to the world map, Start toggles STOP (164 px). Defect 71 fixed
  silent audio (YM2612 status reads no longer clear latched timer flags;
  `$27` reset bits clear/self-clear): the Z80 timer-B sequencer now keys FM
  channels 2-6 and produces audio (frame 1200 peak 6,179, RMS 1510, 242
  key-ons; Fusion title WAV peak 3,553). Analysis COMPLETE (13,331
  instructions, 2,165 blocks); zero exceptions; blockdiff frame 4500 and
  interpreter identical. Fusion captures match (world map tactical). Deeper
  turns not yet validated.
- Andre Agassi Tennis (verified dump, `f3171b9c...`, GM T-101016-01 region JE
  with dump checksum mismatch, registered as `GameId::AndreAgassiTennis`)
  boots through title/main menu/ONE PLAYER GAME/PRACTICE/GRASS/player select
  (`1100:64:5,1500:64:5,2400:64:5,3000:64:5`) into the first grass-court match
  (~frame 3100, validated at 3600). Controls: Right/Left/Up/Down move the
  player (608/608/593/539 px), A/B/C held from 3130 produce distinct ball
  trajectories (32/32/41 px diffs and different hit positions at frame 3170),
  Start returns toward the main menu (70,549 px). Analysis COMPLETE (532
  instructions, 86 blocks); zero exceptions across 98 logs; audio all six
  FM channels + DAC + PSG active with 0 dropped; diffboot 4500, blockdiff
  3100-3649 and interpreter frame 3600 identical. Fusion captures match.
  Later matches not yet validated.
- Aq Renkan Awa (verified dump `e4d9b5f7...`, 1 MiB headerless C&E dump with
  reset SP `$00FFFFFE`, reset entry `$00000100` containing a real 68k reset
  stub copying `$12E-$1FF` to `$FF0000`, registered as `GameId::AqRenkanAwa`)
  boots through C&E intro/title/category menu/New-Continue/character select/
  story dialog/overworld board map/dice spinner/auto-walk into the classroom
  quiz (~frame 5200, validated at 5600). Defect 72 allowed headerless entries
  at `$100` (previously rejected); the untouched original now analyzes
  (19,258 instructions, 1,937 blocks, 0 truncated, one unexecuted data site
  `$023696`, INCOMPLETE), recompiles (1,936 blocks, 471,290 bytes) and runs
  the scripted path. Controls: menu cursor 5,379 px, dice overlay 2,789 px
  (A and C identical), Start map dialog 4,364 px, quiz Down 300 px, C
  confirms and changes question 1,329 px; direct D-pad map movement is
  ignored by design. Zero exceptions; audio YM2612 FM + PCM DAC active (RMS
  2,836, peak 12,611, 0 dropped, PSG unused); diffboot 5000 and blockdiff
  frame 5400 identical; Fusion title/map/classroom captures match.
- The Aquatic Games (verified dump, `2dda22ce...`, GM T-50436 -00 region U,
  registered as `GameId::AquaticGames`) boots through EA splash (Start
  `600:128:5,900:128:5,1200:128:5`)/title/main menu/Training Ground into the
  100M SPLASH event line-up (~1500) and playable race (~1700, validated at
  1900-2200). Controls: C jumps (34,316 px full-screen diff), repeated A/B
  taps swim and advance the buoy/progress bar (33,614 px at frame 5000;
  continuous holds give 0 px), Start pauses/advances to results (832 px);
  alternating B/A from frame 4252 finishes the swim, reaches TOO SLOW, and
  the results screen at 5800 (EVENT/TOTAL SCORE 0010000, FAILED TO QUALIFY -
  GAME OVER). Analysis COMPLETE (7,311 instructions, 979 blocks); zero
  exceptions to 9000 frames; audio silent only while EA splash waits, then
  YM2612 five channels active (RMS 2235, peak 13,435, 0 dropped, PSG
  untouched); blockdiff frames 1500-1900/5000 and diffboot 1800 identical.
  Fusion captures match. Other events not yet validated.
- Arcade Classics (verified dump, `2b199ec7...`, GM MK-1715 -00 region F,
  registered as `GameId::ArcadeClassics`) boots through title (`1300:128:4`)
  /legal/game-select menu (`2400:128:4`) into Centipede setup and playable
  Centipede (`2700:128:4`, gameplay ~2850-2900, validated at 3200); Ultrapong
  (`1300:128:4,2500:2:4,2600:128:4,2800:128:4`), Missile Command
  (`1300:128:4,2500:2:4,2550:2:4,2650:128:4,2800:128:4,3100:128:4`) and the
  Sega-version graphics toggle were also verified. Controls: Centipede D-pad
  moves the shooter (Right/Left/Up 831 px including 731 px field animation; a
  4-frame tap moves exactly 8 px/100 px diff), B/C fire (held score 0->3200,
  1,391 px; tap bullet 12 px); A unused but delivered; Start pauses (1,110
  px) and resumes. Ultrapong Up/Down move the paddle (376 px), Start pauses
  (724 px), A/B/C inert (automatic serve); Missile Command crosshair moves
  56 px, B/C fire 13 px, Start pauses 477 px. Analysis COMPLETE (2,638
  instructions, 310 blocks); zero exceptions across 128 logs; audio all six
  FM channels + DAC + PSG active (peak 12,728, RMS 1885, 0 dropped); diffboot
  3200, blockdiff frames 1-3200 and interpreter frame 3200 identical. Fusion
  captures match. The other compilation entries are not yet validated.
- Arch Rivals (verified dump, `bdebf908...`, GM_T-081056 00 region UE,
  registered as `GameId::ArchRivals`) boots through SEGA/Acclaim/Flying Edge/
  attract/title START/TONIGHT'S MATCH/PLAYER 1 select/GET READY
  (`1220:128:4,1500:128:4,1850:128:4,2100:128:6`) into arena basketball
  gameplay (~2200-2400, validated at 2450). Controls at 2450: Right/Left/Up/
  Down move the player/camera (23,066-23,665 px), A jump/shot (1,739 px), B
  ball/shoot pose (268 px), C knockdown/shove (21,919 px); GET READY is a
  normal Start gate (`$005B40-$005BF4`), not a freeze. Analysis INCOMPLETE
  (3 unsupported data-as-code sites `$010014/$010052/$02015C`, never
  executed; 0 truncated); zero exceptions across 129 logs; audio YM2612
  FM/DAC active with 0 clicks/dropped (PSG unused); blockdiff 2450-2459,
  interpreter frame 2450 and diffboot 3000 identical. Fusion captures match.
  Later match flow not yet validated.
- Ariel the Little Mermaid (verified dump, `f566f6a9...`, GM MK-1041 -00
  region U, registered as `GameId::ArielTheLittleMermaid`) boots through
  title/options/character screen (`1900:128:4,2100:128:4`)/Level 1 card into
  "The Reef" (~frame 2600, validated at 2800). Controls: Right/Left/Up/Down
  swim and scroll (45,714/4,178/4,178/33,359 px), A fires a rising projectile
  and decreases ammo 20->19 (924 px), B shows a bubble effect (896 px), C
  summons the yellow fish friend and changes the HUD cell (2,449 px), Start
  opens the reef map (69,115 px; second Start exits) and A/B/C on the map open
  the Treasure 5000 card. Analysis COMPLETE (6,401 instructions, 925 blocks,
  0 unsupported); zero exceptions across 216 runs; audio all six FM channels
  + PSG + stage DAC active with 0 dropped; blockdiff 2550-2799, interpreter
  frame 2800 and diffboot 3600 identical. The cramped options-menu tilemap
  matches the ROM's VRAM rows. Fusion captures match. Later levels not yet
  validated.
- Arnold Palmer Tournament Golf (verified dump, `bd977038...`, MK 00001203-00
  region UE, registered as `GameId::ArnoldPalmerTournamentGolf`) boots through
  title/name entry into Hole 1 with the 3-click A swing
  (`1200:128:3,1500:64:5,1800:2:60,1900:64:3,2700:64:5,3000:64:5,3400:64:5,3700:64:5,4000:64:5,4300:64:5,4600:64:5,4900:64:5,5200:64:5,5400:64:5,5435:64:5,5465:64:5`):
  backswing 5400, power 5435, impact 5465; ball flight ends in the rough and
  the next-shot caddy view appears at 6200 (`310 YARDS REMAINING`, SHOT 2).
  Controls verified at frame 5700: Left/Right aim pan the camera (6,421/
  4,257 px), Down changes club 1W->3W (137 px), C opens ADVICE/GREEN/SCORE
  (4,194 px), B cancels gauge setup (5,168 px), Start opens SOUND SELECT
  (66,902 px), full swing vs no third click 9,376 px, and timing changes the
  drive from 29 to 198 yards (1,788 px). Analysis COMPLETE (426 instructions,
  61 blocks); zero exceptions; audio FM + PSG all six channels active with 0
  dropped; diffboot 6500, blockdiff 5300-6299 and interpreter frame 6200
  identical. Fusion captures match. Later holes not yet validated.
- Arrow Flash (verified dump, `0f418edf...`, GM 00004039-00 region JUE,
  registered as `GameId::ArrowFlash`) boots through title/main menu
  (`850:128:4,1200:128:4`) into Stage 1 ocean flight with the ship
  controllable around frames 1695-1700 (validated at 1720-1750). Controls:
  Right/Left/Up/Down move the ship (660/660/633/657 px), A tap transforms it
  into a horizontal jet (366 px), B tap fires a yellow projectile (44 px), C
  tap triggers the Arrow Flash blast and uses the HUD gauge (1,617 px).
  Extended scripted play scores 5320 by frame 3200 and reaches Continue 10->
  09 at 3650; Start restarts Stage 1 by 3900. Analysis COMPLETE (647
  instructions, 91 blocks); zero exceptions; audio multi-channel YM2612/PSG
  active with 0 dropped; diffboot 2000, blockdiff 1700-1999 and per-block
  frame 1800 and interpreter frame 2000 identical. Fusion title/menu captures
  match. Later stages not yet validated.
- Assault Suits Leynos / Target Earth (verified dump, `db851cc1...`, GM
  T-25013 -00 region J, registered as `GameId::AssaultSuitsLeynos`) boots
  through intro/title/story/Stage 1 Ganymede base card/briefing
  (`2500:128:2,3400:128:2,4000:128:2,4400:128:2,4800:128:2,5200:128:2,5600:128:2,6000:128:2`)
  into controllable mech gameplay by ~6300 (validated at 6370-6500). Controls:
  Right/Left run and scroll the stage (12,628/11,961 px), Up/Down aim/crouch
  pose (127/128 px), A fires (ammo 20->17, 269 px; held 20->11), B jumps
  15,076 px with landing blast 1,656 px, Start opens the pause/status overlay
  (8,372 px); C is delivered on the pad but gated by the current L-GI-GUN
  inventory. Analysis COMPLETE (1,134 instructions, 150 blocks); zero
  exceptions; audio all six FM channels + PSG active (peak 19,673, RMS 2308,
  0 dropped); diffboot 6500, blockdiff 6300-6359 and interpreter frame 6370
  identical. Fusion captures match. Later stages not yet validated.
- Asterix and the Great Rescue (verified dump, `d65159bb...`, GM MK-1532 -00
  region U, registered as `GameId::AsterixAndTheGreatRescue`) boots through
  SEGA/Asterix/legal/title/story/map/character select (Right+A starts Obelix)
  into the GAULISH VILLAGE card at 4700 and controllable gameplay from 5000
  (`2000:128:8,4500:64:8`; validated at 5030/5300/5600). Controls: Right walks
  and scrolls and scores 000000->000300 (36,945 px), Left 981 px, Down
  crouches 846 px, A jumps 1,379 px, B action pose 649 px, Start pauses with
  timer frozen (1,789 px); C/Up have no effect on flat ground but are
  delivered. Holding Right reaches the completion tally (002220) at ~5980,
  black transition 6020 and map return 6100 normally. Analysis COMPLETE
  (8,982 instructions, 1,124 blocks); zero exceptions; audio all six FM
  channels active (peak 25,201, RMS 5249, 0 dropped); diffboot 6000,
  blockdiff 5300-5359 and interpreter frame 5300 identical. Fusion captures
  match. Later stages not yet validated.
- Atomic Robo Kid (verified dump, `60ed9090...`, GM T-24016 -00 region U with
  dump checksum mismatch, registered as `GameId::AtomicRoboKid`) boots
  through title/START-OPTIONS (`2160:128:4,2400:128:4,2500:128:4`) into Act 1
  (~frame 2650, validated at 2700/4000). Controls at 4000: Right walks/
  scrolls and scores (38,381 px), Left 3,264 px, A fires with muzzle/score
  100 (711 px), B poses standing (565 px) and jumps while moving, Up after a
  jump activates high thruster flight (50,643 px); C/Down have no effect
  (masks confirmed at `$F602/$855E`). Analysis INCOMPLETE (1 unsupported
  `$0003DE` illegal-MOVEQ analyzer false positive inside a MOVEM opcode
  guarded by `$F62A==0`, never executed; 56 blocks found); zero exceptions
  through 8000-frame scripted play (score 2200), audio five FM channels active
  (peak 20,292, RMS 2499, 0 dropped, PSG/DAC unused); blockdiff 2700/3980 and
  per-frame 0-3999 identical. Fusion captures match. Later acts not yet
  validated.
- ATP Tour Championship Tennis (verified dump, `075918eb...`, GM MK-1234 -50
  region E, registered as `GameId::AtpTourChampionshipTennis`) boots through
  title/Main Menu/Game Setup/Exhibition/grass court
  (`300:32:5,3200:128:5,3500:2:5,3550:64:5,4500:128:5,4700:64:5,6000:64:5`)
  into the ready-server exhibition match at frame 7200 (score HUD 0-0).
  Defect 73 fixed the European PAL console version from the invalid `$40` to
  export PAL `$C0`, removing the `"DEVELOPED FOR USE ONLY WITH PAL AND FRENCH
  SECAM"` boot loop at `$003370`; the stock ROM now reaches the same PC
  `$01056A` and a pixel-identical frame 7200 vs the patched validation capture.
  Controls at 7200: Right/Left/Down move the player (764/764/457 px), A/B/C
  serve toss/ball contact (1,338 px each, identical action), Start opens
  PAUSE (431 px); Up is delivered but gated pre-serve. Analysis COMPLETE
  (848 instructions, 139 blocks); zero exceptions; audio YM2612/DAC/PSG active
  (peak 18,480, 0 dropped); interpreter frame 7200 0 pixels with identical
  RAM/CPU state. Fusion captures match. Later rounds not yet validated.
- Awesome Possum Kicks Dr. Machino's Butt (verified dump, `b4366b78...`, GM
  T-48226 -00 region UJE, registered as `GameId::AwesomePossum`) boots through
  title/options (`1200:128:5`) into Rain Forest Level 1 at ~frame 1750
  (validated at 2000) with the intro card at 1400-1600. Controls at 2000/1970:
  Right/Left walk 1,460/1,486 px, Down crouches 952 px, A/B/C all execute the
  same jump action (37,384 px, pixel-identical to each other), Start pauses
  with `- PAUSED -` overlay (1,321 px); every mask confirmed on port 0.
  Analysis COMPLETE (11,318 instructions, 1,808 blocks); zero exceptions;
  audio all six FM channels + PSG + DAC active with 0 dropped (15 click
  crossings disappear with MD_NO_DAC); diffboot 5000, blockdiff 2200-2229 and
  interpreter frame 2200 identical. Fusion captures match. Later levels not
  yet validated.
- AWS Pro Moves Soccer (verified dump, `4f865447...`, GM T-021016-00 region U,
  registered as `GameId::AwsProMovesSoccer`) boots through ASCIIWAVE logo/
  title/MAIN MENU/Exhibition/Argentina-Australia team select/squad screens
  (`1800:128:5,2180:2:3,2220:2:3,2260:2:3,2300:64:5,2400:64:5,2500:64:5,2800:128:5,2950:128:5`)
  into the first playable match at ~3300 (validated at 4000, clock 00:08).
  Controls at 4000: Right/Left/Up/Down move (332/640/512/394 px), A switches
  the active-player bracket (220 px), B performs the action animation
  (878 px), Start opens pause (`ARGENTINA / SUBSTITUTE PLAYER / RESUME GAME /
  QUIT GAME`), and A on RESUME advances the clock 00:08->00:12; C is inert in
  this context (delivered). Static analysis COMPLETE (175 instructions, 20
  blocks, 0 unsupported); the upper-ROM game code is compiled dynamically
  (3,259 JIT blocks / 682,605 bytes by frame 9000, no failed blocks); zero
  exceptions, DMA rejects 0; audio all six FM channels + DAC active with 0
  dropped; blockdiff 3300-3399/3600 and interpreter frame 4000 (PC `$07199E`)
  identical, diffboot 4000. Fusion captures match. Later match events not yet
  validated.
- Ayrton Senna's Super Monaco GP II (verified dump, `c0220660...`, MK
  00001135-00 region U, registered as
  `GameId::AyrtonSennaSuperMonacoGP2`) boots through title/static Senna
  portrait (A or C advances; B/Start do not)/track select/Brazil description/
  transmission select
  (`4800:128:5,5500:64:5,5800:64:5,6600:64:5,6900:64:5,6960:16:1000`) into
  the PRELIMINARY RACE at Brazil (~frame 7300, controllable by 7700). Controls
  at 7700 with B held (baseline 105 km/h): Left/Right steer off-road 118 km/h
  /57 km/h (21,899/20,952 px), A brakes to 0 km/h (27,698 px), C and Down give
  0 px, Up alone does not accelerate (stationary) while B+Up shifts to 108
  km/h (14,789 px), Start pauses with the frame frozen; the portrait stage
  wait is an input wait, not a freeze. Analysis COMPLETE (394 instructions,
  79 blocks); zero exceptions; audio five FM channels + DAC active with 0
  dropped; blockdiff 7700-7729, interpreter frame 7700 and diffboot 8000
  identical. Fusion captures match. Later races not yet validated.

## Graphics

- VDP plane and sprite rendering is implemented and unit-tested in isolation.
- The launcher's D3D11 path displays the 320×224 framebuffer at a paced 59.92 Hz.
- The viewport is derived from the actual swap-chain size every frame, so resizing
  and maximizing scale the picture. Presentation options: integer scaling, Wide
  screen (16:9), Fill window (stretch, no bars) and anti-aliasing (Off — the
  default, pixel-sharp — FXAA, or Smooth: Catmull-Rom bicubic upscale with
  CAS sharpening, replacing the former bilinear FXAA+LINEAR mode whose
  upscaling just blurred the pixel art).
- FXAA is a post-process pass over an off-screen copy of the scaled scene at
  back-buffer resolution; the filter is skipped on flat areas so pixel art and
  text keep their shape.
- The per-line renderer parses the sprite list once per scanline and composites
  through per-line buffers. Sprite tiles are stored column-major (vertical first),
  the palette/priority/flip flags come from the tile-ID word, and the per-line
  limits (20/16 sprites, 320/256 pixels) are enforced.
- `game.ini` metadata is not generated. The game's own title menu is ROM code;
  an extra literal menu item would require patching the ROM. Instead, **F2**
  (Back+Start / Share+Options / L3+R3 on a controller, or the window system menu's **Extras...** entry)
  opens a host-side Extras panel with all launcher settings (including the
  in-game Controls page for keyboard/Xbox/PlayStation remapping with Mega
  Drive action labels). It pauses emulation, applies changes live and saves
  them to the build's `settings.ini`.
- The launch flow is: recompile to create `Release`, then play the generated
  executable. In-game settings changes persist in `Release\settings.ini`; the
  launcher does not overwrite them on Play and recompiles only create the file
  when it is missing.
- Plane A, plane B, window, all four hscroll modes, per-column vertical scroll and
  the A/B-interleaved VSRAM are implemented; the forest stage now renders the
  midground trunks that were previously scrolled off-screen.
- Shadow/highlight mode is implemented, including sprite colour `3Eh`/`3Fh`
  operator pixels (`3Eh` highlights, `3Fh` shadows, and shadow over shadow does
  not darken twice) and low-priority tile/backdrop dimming; the `OPTIONS` screen
  now matches the Fusion layout instead of showing bright operator-pixel blocks.
  Operator handling is conditional on the S/TE enable bit: with shadow/highlight
  disabled, `3Eh`/`3Fh` are plain palette-3 colours (see defect 11 below).
- Title screen, intro story screens and attract-mode gameplay render correctly and
  match Kega Fusion 3.64 (USA country) frame-for-frame in structure.
- Round 1-2 (the waterfall cavern) renders pixel-identically to the reference
  map at the cave entrance: a 320x224 frame compares with a mean absolute error
  of ~3/255 including the player, enemies and item box.
- Standard interlace (register $0C LSM = 01) is rendered progressively;
  double-resolution interlace (LSM = 11) renders one field (even logical
  lines) per frame, matching reference-emulator presentation. Exact FIFO
  timing is not implemented.

## Audio

- The Z80 driver is uploaded and executed.
- YM2612 has the real banked operator register layout (bank 0 for channels 1-3,
  bank 1 for channels 4-6), the eight FM algorithms following the hardware
  connections, operator feedback with the hardware shift, per-operator
  total-level/envelope synthesis using the hardware envelope-generator tables
  (rate select/shift/increment, key scaling, `clock/144/3` sub-rate), pan and
  DAC channel 6.
- Key-on/off decodes the register `$28` channel field (0,1,2/4,5,6) and the
  per-operator bits, so all five channels the driver uses (1-5) are keyed and
  voiced correctly. The driver makes no PSG or FM-DAC accesses in the tested
  scenes, so drums and percussion come from FM channels.
- Percussive patches (sustain level 15) now decay at their programmed rate instead
  of collapsing into 3 ms clicks, which makes the percussion audible; slow decays
  keep their level for seconds.
- Timers A/B run at the chip sample rate with hardware reload and status
  semantics; YM pitch is generated directly at 44.1 kHz.
- Native hooks extend the game without patching the ROM: the title menu gains an
  EXTRAS entry below OPTIONS (cursor wrap, label in the game's font) that opens an
  in-game settings page with the launcher's options, drawn in the game's own
  font. The page also toggles High Quality Audio (2x oversampled FM rendering
  with anti-alias decimation) and Bass Boost (low-shelf on the final mix).
  Mods are installed only for the ROM hashes they were written for (see
  `megadrive/game_id`). See `docs/ARCHITECTURE.md` and `docs/AUDIO.md`.
- A soft-knee limiter keeps loud passages below full scale instead
  of hard clipping; note retriggers keep the operator phase/envelope so they do
  not click, and DAC writes are captured per line instead of collapsing to the
  last value.
- PSG uses the SN76489 latch format and correct per-sample pitch timing; a
  period register of 0 is treated as the 10-bit wrap value 1024 (lowest tone,
  ~109 Hz) instead of being clamped to a near-Nyquist buzz (defect 68).
- The launcher exposes master, music and effects volume. Music scales FM channels
  1-4; effects scales FM channels 5-6, the DAC and the PSG (the Shinobi III driver
  adds its effect key-ons on the last two FM channels).
- WASAPI shared-mode output starts at 44.1 kHz and the mixer is drained without
  underruns (`audio_dropped=0`).
- `MD_AUDIO_PROBE=1` reports non-zero peak/RMS on the story, title and attract
  scenes.
- A Kega Fusion 3.64 capture of the Round 1 stage music was aligned by its
  silence edges and compared band by band: mean absolute difference is ~0.7-1.2 dB
  from 20 Hz to 9 kHz and ~3 dB in 9-20 kHz. Soundtrack accuracy beyond band
  balance is **not claimed**; LFO, SSG-EG, the DAC/filter response and
  native-rate decimation are not implemented.

## Performance

- CPU-only headless runs reach ~1,700 frames/s (`MD_NO_RENDER=1`).
- Headless runs with full per-line VDP rendering reach ~240-500 frames/s depending
  on the scene.
- Presentation is paced to 59.92 Hz and measured at 59.8-60.0 FPS in the title bar.
- The current limitation is compatibility coverage, not host throughput.

## Compatibility matrix

| Feature | Status |
|---|---|
| ROM header / reset | Verified; headerless images with code at `$100` and reset entry `$100` accepted (defect 72); checksum/region metadata read when the SEGA signature is present |
| Console version register (`$A10001`) | Japan NTSC `$00`, export NTSC `$80`, export PAL `$C0` (defect 73); VDP PAL status follows bit 6; per-game overrides only for non-standard headers |
| Multiple ROMs | Recompile works for any Mega Drive ROM; Sonic the Hedgehog boots and recompiles, Shinobi III remains fully supported |
| Per-game behaviour | Keyed on ROM SHA-256 (`megadrive/game_id`), not file names |
| 68000 decoder on executed code | Verified against Capstone 5.0 (0 mnemonic/length differences) |
| Native x64 execution | Verified (JIT vs. interpreter, no divergence) |
| Code execution from work RAM | Implemented and exercised (`$FF0004` trampoline) |
| Recompilation cache | Verified; RAM blocks are not persisted |
| Battery-backed SRAM / FRAM | Implemented from the ROM header (`$1B0` block): word / byte-even / byte-odd lanes, atomic `.srm` persistence under `saves/`; Phantasy Star II/III/IV title flows verified (defect 39); Sonic 3 FRAM (512-byte `.srm` written by the file-select flow) and FIFA Soccer '95 (8192-byte `.srm`) verified |
| Serial EEPROM (`$E8`) | Implemented for the 93C46-class microwire protocol; shares `.srm` persistence (16 Ton, defect 45) |
| Save states | Implemented with 8 slots (`saves/<game>_slotN.state`, F8 save, F9 load, F6/F7 slot): full 68000/RAM/SRAM/VDP/Z80/YM2612/PSG/pad/timing snapshot keyed to ROM SHA-256, validated by CRC-32; differential round-trip test in `retrotests` |
| VDP register/VRAM/CRAM/VSRAM access | Implemented and exercised |
| VDP DMA (68k→VRAM/CRAM/VSRAM, fill, copy) | Implemented and exercised; VRAM copy is byte-granular like hardware (defect 69) |
| VDP plane/sprite/window rendering | Implemented; matches Fusion reference; window replaces plane A inside its region (defect 66) |
| Reference interpreter timing | Matches JIT block-cycle prologue for mid-block helpers (defect 67) |
| JIT MOVEM load with base register in mask | Uses original effective address for all slots (defect 70, cache version 23) |
| PSG period 0 | Treated as 10-bit wrap 1024 / ~109 Hz lowest tone (defect 68) |
| Compressed artwork and tilemaps | **Fixed** (optimizer constant-fold bug) |
| Z80 sound driver startup | Verified (PC/SP/cycles observed) |
| Z80 VBlank interrupt | Asserted every frame independently of the 68000 VInt enable (defect 65); the Z80's IFF1 gates delivery |
| YM2612/PSG | Functional; hardware EG tables, algorithms, feedback and timer rate fixed; status reads keep latched timer flags and `$27` reset bits clear/self-clear (defect 71); band balance compared with Fusion, timbre still approximate |
| Controller input | Implemented for Player 1 **and** Player 2 (3/6-button; independent remappable keyboard/XInput/PlayStation bindings per player in Settings > Controls — keyboard Player 1 arrows+Z/X/C+Enter, Player 2 WASD+F/G/H+Space; the first connected XInput/Sony pad drives Player 1, the second drives Player 2; generic HID/DirectInput PlayStation-style pads feed the same PlayStation binding column via a DirectInput fallback) |
| Intro/title screens | Reached, stable and rendered correctly |
| Attract-mode gameplay | Renders correctly (HUD + stage) |
| Interactive play / menus | Validated with scripted Start/D-pad input (`GAME`/`OPTIONS`) |
| Round 1 (forest → lava → waterfall → boss) | **Playable**; boss black screen fixed (JIT `MOVEM` defect 13) |
| Stage-end `GO` markers and hit effects | Fixed (palette-3 `3Eh`/`3Fh` operator gating) |
| VDP status register | Fixed (hardwired bits + FIFO-empty flag) |
| 60 FPS presentation | Pacing implemented and measured |

## Next steps

1. Validate rounds 2-8 (or at least their bosses and round-clear flow) by replaying
   recorded input movies.
2. Extend the audio comparison to other rounds and sound effects, and close the
   timbre gap (LFO, SSG-EG, native-rate decimation).
3. Implement standard-interlace field alternation (double-resolution
   interlace already renders one field; see defect 26).
4. Platform expansion (`docs/ROADMAP.md`, Phase 9): define the per-platform
   boundary and bring the next retro platform through the full
   decoder/IR/interpreter/JIT/hardware pipeline. Its evidence belongs in a
   new, labelled section — this Mega Drive report gains no other-platform
   claims in the meantime.
