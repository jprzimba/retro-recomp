# SNES APU: SPC700 + S-DSP (mailbox/IPL modelled; audio silent)

**Status: experimental — no sound is produced.** `src/snes/apu.*` models the
4-byte CPU<->APU mailbox and the built-in IPL boot/upload protocol, which is
enough for the main CPU to upload its sound driver and continue booting. The
SPC700 CPU and S-DSP are not executed yet; uploaded code stays in ARAM and
audio is silent. The platform is not validated (`docs/SNES.md`).

## Implemented (`src/snes/apu.*`)

- **Mailbox `$2140-$2143`** (mirrored through `$2140-$217F`): host writes
  update SPC-visible ports `$F4-$F7`; host reads return the APU-side ports.
- **IPL boot ROM behaviour** (modelled at the port level, following the
  protocol documented in Fullsnes and the SNESdev/SnesLab IPL references):
  - Reset outputs the ready signal `$AA/$BB` on ports 0/1.
  - Initial `$CC` command on port 0 latches the destination from ports 2/3
    and the command from port 1; port 0 echoes `$CC`.
  - Block transfer: for each byte the host sets the byte index in port 0 and
    data in port 1; when the index matches the expected counter the data byte
    is stored in 64 KiB ARAM, the index is echoed back on port 0 and the
    counter increments (8-bit wrap). A terminating counter greater (signed)
    than the expected index finishes the block; port 1 selects execution (0)
    or a follow-up block (non-zero), with the next address in ports 2/3.
  - Entry (`port 1 == 0`): the entry point is recorded (`entryPoint()`), the
    kick counter is acknowledged and the ready signal is re-armed after the
    host clears the mailbox. This supports multi-stage uploads such as Super
    Mario World, which uploads its driver in two stages (11,974 + 28,528 =
    40,502+ bytes into ARAM; 46,163 bytes after later in-game uploads).
- **ARAM** 64 KiB buffer is exposed for inspection/tests.

## Not implemented yet (planned)

- **SPC700 CPU**: its own 8-bit opcode set (NOT the 65C816, and never encoded
  in the Mega Drive Z80 or the SNES CPU modules), direct page, stack, I/O
  ports `$F0-$FF`, hardware timers (`$FA-$FC`), IPL/control bits (`$F1`).
  The IPL ROM itself is not embedded; its observable port protocol is modelled
  in C++ as described above.
- **S-DSP**: 8 channels, BRR sample decode (filters, loop/end flags), pitch
  modulation, ADSR/GAIN envelopes, echo buffer/FIR, noise, master/echo
  volumes, ENDX/ENVX status, 32 kHz sample clock; the host writes DSP
  registers through `$2140-$2143` via the SPC700 currently have no effect.
- **Mixing/output**: no stereo sample production, no resampling, no WASAPI
  output in `snesgame`, no audio probe evidence.

## Evidence today

- `tests/test_snes_cpu.cpp` and `snesretrotool frames` exercise the IPL
  handshake against the real Super Mario World dump: both stages complete
  (`iplDone() == true`, entry `$0500`) and the uploaded byte counts match
  between the reference interpreter and the JIT.
- No audio comparison against Snes9x has been possible because no audio is
  generated yet.
