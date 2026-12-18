# SNES APU: SPC700 + S-DSP (planned)

**Status: planned — not implemented.** The SNES audio subsystem is a separate
sound CPU (Sony SPC700) with 64 KiB of ARAM, plus the S-DSP sample player.
This document records the scope the future APU must cover; no SNES audio is
produced by Retro Recomp today. See `docs/SNES.md` for platform status.

## Planned model scope

- **SPC700 CPU:** its own 8-bit core (registers A, X, Y, S, PC, PSW; direct
  page, stack, and its own opcode set) executing the sound driver from ARAM;
  it is *not* the 65C816 and must not be encoded into the Mega Drive's Z80
  modules or the SNES CPU's decoder.
- **I/O and timers:** the SPC700's four I/O ports (`$F4-$F7`) carry the
  68k↔APU mailbox; the two hardware timers (`$FA-$FC`) pace the driver; the
  IPL boot ROM at `$FFC0-$FFFF` and the port-$F1 control bits (IPL enable,
  ROM enable, timer reset) are modelled.
- **S-DSP:** 8 hardware channels, 16-bit PCM samples in ARAM with the
  directory/loop flags, pitch modulation, echo buffer, noise, master
  volume/echo volume, and the 32 kHz sample clock; the 68k reads the S-DSP
  registers through `$2140-$2143`.
- **Timing:** the APU runs on its own clock (~1.024 MHz) against the master
  clock; the mailbox/timer handshake with the 68k must stay deterministic.

## Planned deliverables

1. `src/snes/apu/` — SPC700 interpreter (planned alongside the SNES CPU
   frontend), ARAM/bus model, S-DSP sample renderer, port mailbox.
2. Decoder and interpreter tests for the SPC700 opcode set, plus S-DSP
   register tests (pitch, echo, noise).
3. Audio comparison against Snes9x captures for each validated game.

Nothing in this file is evidence of working SNES audio; see
`docs/SNES_GAMES.md` for validation status.
