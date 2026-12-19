# SNES APU: SPC700 + S-DSP (experimental audio)

**Status: experimental baseline with working game audio.** `src/snes/apu.*`,
`src/snes/apu/spc700.*` and `src/snes/apu/dsp.*` implement the SNES audio
subsystem: an SPC700 CPU executing uploaded sound drivers in 64 KiB ARAM, the
IPL boot/upload protocol, hardware timers, the 4-byte CPU<->APU mailbox and an
8-voice S-DSP producing stereo 32 kHz audio resampled to the shared 44.1 kHz
host output. Super Mario World boots, its sound driver runs, and its title
screen produces active stereo music/SFX. The implementation is not yet
cycle-accurate or compared against Snes9x audio, so the SNES platform remains
experimental/planned (`docs/SNES.md`).

## Implemented

- **SPC700 CPU** (`src/snes/apu/spc700.*`): complete 256-opcode interpreter
  with the SPC700 direct page/stack/PSW model, direct/indirect/indexed
  addressing, 8- and 16-bit ALU, BCD DAA/DAS, MUL/DIV, bit operations,
  TCALL/PCALL/CALL/RET/RETI/BRK, branches and WAIT/STOP. One CPU cycle is one
  read/write/idle access; the APU advances the timers and DSP every cycle.
  The core is separate from the 65C816 and from the Mega Drive Z80.
- **SPC700 I/O and timers** (`src/snes/apu.*`): `$F0` TEST, `$F1` CONTROL
  (timer enables, port clears, IPL ROM mapping), `$F2/$F3` DSP address/data,
  `$F4-$F7` CPUIO mailbox, `$F8/$F9` AUXIO, `$FA-$FC` timer dividers and
  `$FD-$FF` timer outputs (8 kHz timers 0/1, 64 kHz timer 2). CONTROL bits 4-5
  reset the SPC-side CPUIO input latches (`$F4-$F7` as seen by the SPC700) and
  preserve the SPC->main output latches; disabled timers reset TnOUT and the
  divider. Fixing that latch direction removed long silent gaps in Contra III
  and JIT/interpreter audio divergence in Castlevania IV.
- **IPL boot/upload protocol**: the 64-byte IPL ROM behavior at `$FFC0` is
  emulated at instruction/port level: power-on `$AA/$BB` ready, `$CC` start,
  address/command block handshake, byte-index echo into ARAM, multi-block
  continuation, `JMP [$0000+X]` entry handoff and re-entry at `$FFC0` for
  staged uploads. `iplDone()`, `entryPoint()` and `bytesUploaded()` expose the
  stage-1 IPL transfer count (11,974 bytes for Super Mario World); subsequent
  stages are received and written to ARAM by the uploaded SMW driver's own
  port protocol.
- **S-DSP** (`src/snes/apu/dsp.*`): 128-register map, 8 voices, BRR block
  decode with the four IIR filters and loop/end flags, 14-bit pitch with
  pitch modulation (PMON), ADSR and GAIN envelopes with the documented rate
  table, noise generator (NON/FLG), per-voice/main volumes, key-on/key-off,
  ENDX/ENVX/OUTX status, echo buffer with 8-tap FIR/feedback (ESA/EDL/EFB/
  EVOL/EON/FLG echo-write), and soft reset/mute. Voice-level linear
  interpolation, simplified KON delay and the documented quirks are pending.
- **Output and host audio**:
  - S-DSP 32 kHz stereo is resampled to 44.1 kHz and pushed into the shared
    platform-neutral `AudioMixer` ring (`src/common/audio_mixer.*`), consumed
    by WASAPI in `snesgame`.
  - **All shared audio options work on SNES**:
    - `audioEnabled`: starts/stops the WASAPI output thread (including live
      changes from the in-game F2 Extras panel);
    - master `volume`: applied by the shared `AudioMixer` gain;
    - `musicVolume` / `sfxVolume`: independent S-DSP bus gains. Voices are
      classified at key-on by their BRR loop/end flags — looping/long
      samples feed the music bus, one-shot End+Mute samples and noise feed
      the effects bus;
    - `highQualityAudio`: switches the 32->44.1 kHz resampler from linear to
      4-point Catmull-Rom cubic interpolation;
    - `bassBoost`: +12 dB low-shelf below ~160 Hz on the final 44.1 kHz mix
      (same filter response as the Mega Drive host, with soft-knee limiting).
  - The in-game F2 Extras **Video & Audio** page exposes Enable Audio, master/
    music/effects volumes, High quality audio and Bass boost; the launcher's
    Audio tab writes the same fields into `ReleaseSNES/settings.ini`.

## Evidence today

- `tests/test_snes_audio.cpp`:
  - synthetic BRR voice through the full S-DSP (loop, pitch, gain, envelope,
    stereo output) and independent music/effects bus gains;
  - synthetic SPC700 program uploaded through the IPL port handshake,
    executed by the SPC700, writing a marker to `$2140` (host `$2140` read).
- `tests/test_snes_jit.cpp`: Super Mario World 400-frame JIT vs reference
  interpreter differential — pixel-identical framebuffers, identical WRAM,
  11,974 IPL bytes, 0 compile failures, and active audio (peak 3,981, RMS
  429.52 at that frame); 56 `snestests` pass.
- `snesretrotool frames ... --wav`: 1,200-frame Super Mario World capture
  produced 883,274 stereo 44.1 kHz frames with audio peak 6,854, RMS 728.86
  (653,375 non-zero frames) and no dropped frames when drained; the
  title-screen music is continuous after boot initialization.
- Audio option probe over 800-frame captures after the title starts:
  default RMS 755.5 / peak 5,935; `--music 0` RMS 316.9; `--sfx 0` RMS 687.8;
  `--hq` RMS 759.2 / peak 5,960; `--bass` RMS 1,051.1 / peak 11,958.
- Packaged `snesgame` starts the WASAPI output at 44.1 kHz and logged
  `audio_underruns=0` over a live title-screen run.
- The APU test suite covers the CONTROL input-latch reset direction
  (`snes_apu_control_input_reset_preserves_output_ports`).
- After the CONTROL latch/timer fixes, Contra III's 5,400-frame WAV
  (90.13 s, Stage 1 reachable) produced 3,974,607 stereo frames with peak
  25,137, RMS 2,145.33, 3,360,144 non-zero frames and 0 dropped; Stage 1
  music/SFX are active instead of the earlier 15 s silent gap. Castlevania IV
  (3,100 frames, 51.74 s, Stage 1 movement/whip script) produced 2,281,733
  frames with peak 11,474, RMS 1,072.13, 1,689,632 non-zero frames and 0
  dropped in JIT; the reference interpreter also produced active audio
  (RMS ~1,075 in the comparison log) instead of the earlier JIT-only silence.
- Current Chrono Trigger 16,100-frame opening-bedroom run produced 268.72 s
  stereo 44.1 kHz WAV in JIT (peak 11,546, RMS 758.62, 7,054,240/11,850,362
  non-zero sample frames, 0 clipping, 0 dropped; `--interp` peak 11,418, RMS
  758.06, 0 dropped), with audio active from ~1 s through the intro and
  bedroom scene; Snes9x audio comparison is still not done.
- Current Super Metroid PAL 11,500-frame Ceres-station run produced 229.98 s
  stereo 44.1 kHz WAV in JIT (peak L/R 9,061/8,476, RMS L/R 1,129.76/1,093.46,
  9,466,730/10,142,074 non-zero frames, 0 clipping, 0 dropped; `--interp` peak
  9,089/8,453, RMS 1,131.11/1,093.83, 0 dropped); audio starts after the
  initial boot logos and stays active through title/select/intro/gameplay.
  Snes9x audio comparison is still not done.

## Not implemented / approximate (planned)

- S-DSP accuracy: Gaussian interpolation table, exact 32-clock pipeline
  timings, KON/KOFF 1-2 sample latch quirks, exact echo/FIR overflow and
  address-delay behavior, exact envelope phase alignment, and hardware
  waitstates/TEST crashes.
- Snes9x audio comparison (waveform/spectral) and audio validation across the
  wider SNES library; the platform remains planned until PPU and audio
  accuracy evidence is complete (`docs/SNES_GAMES.md`).
