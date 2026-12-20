# SNES APU: SPC700 + S-DSP (experimental audio)

**Status: experimental baseline with working game audio.** `src/core/snes/apu.*`,
`src/core/snes/apu/spc700.*` and `src/core/snes/apu/dsp.*` implement the SNES audio
subsystem: an SPC700 CPU executing uploaded sound drivers in 64 KiB ARAM, the
IPL boot/upload protocol, hardware timers, the 4-byte CPU<->APU mailbox and an
8-voice S-DSP producing stereo 32 kHz audio resampled to the shared 44.1 kHz
host output. Super Mario World boots and its sound driver runs; the current
validation batch (Mega Man X, Mortal Kombat, MKII, MK3, Ultimate MK3) also
produces active music/SFX (headless WAV captures under `build/val_snes/`).
The implementation is still not cycle-accurate. Full-scale BRR decoding
(16-bit DAC samples), 12-sample ring look-ahead and the 512-entry Gaussian
interpolation table now match Snes9x 1.63's S-DSP level and timbre closely
(headless full-run RMS within ~1-2% on the current batch); host resampling
(44.1 kHz linear/cubic vs Snes9x 32,040 Hz), exact 32-clock pipeline/KON/echo
timing and waveform-level validation remain open, so the SNES platform stays
experimental/planned (`docs/SNES.md`).

## Implemented

- **SPC700 CPU** (`src/core/snes/apu/spc700.*`): complete 256-opcode interpreter
  with the SPC700 direct page/stack/PSW model, direct/indirect/indexed
  addressing, 8- and 16-bit ALU, BCD DAA/DAS, MUL/DIV, bit operations,
  TCALL/PCALL/CALL/RET/RETI/BRK, branches and WAIT/STOP. One CPU cycle is one
  read/write/idle access; the APU advances the timers and DSP every cycle.
  The core is separate from the 65C816 and from the Mega Drive Z80.
- **SPC700 I/O and timers** (`src/core/snes/apu.*`): `$F0` TEST, `$F1` CONTROL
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
  port protocol. The transfer state machine tracks per-port write sequence
  numbers and waits for both the progress index (`$2140`) and data byte
  (`$2141`) writes before consuming a byte, supporting data-first and
  index-first uploaders with arbitrary APU sync between the two stores
  (MK3/UMK3's index-first uploader used to corrupt ARAM only on the
  per-instruction interpreter path; the JIT block timing masked it).
- **Optional SFA2 Apply Patches (game-code patch):** for the exact Street
  Fighter Alpha 2 (USA) dump, the **Apply Patches** setting
  (`src/core/snes/patches.*`) applies the selective fast-upload patch to bank `$C7`:
  the bulk sample uploader at `$C7:0452` sends three bytes per handshake
  (`$2141/$2142/$2143` data, `$2140` acknowledge), the 17 H/V-blank throttle
  gates become NOPs, and the SPC700 byte receiver at `$0EC9` is faster. The
  other six uploaders and the IPL boot ROM keep the stock one-byte protocol,
  so every sound path keeps loading. The same option also corrects Sodom's
  name (KATANA -> SODOM) on the life bar, select, VS and VS results screens.
  It is not an emulator timing change and defaults off; the post-FIGHT upload
  drops from 181 frames (~3.0 s) to 49 frames (~0.82 s).
- **S-DSP** (`src/core/snes/apu/dsp.*`): 128-register map, 8 voices, BRR decode at
  full 16-bit DAC scale with the four IIR filters and loop/end flags, 12-sample
  ring buffer with 4-sample chunk look-ahead across BRR block boundaries, the
  512-entry hardware Gaussian interpolation kernel, immediate End+Mute
  silencing, 14-bit pitch with pitch modulation (PMON) using the previous
  voice's current output, ADSR and GAIN envelopes with the documented rate
  table, noise generator (NON/FLG), per-voice/main volumes, key-on/key-off,
  ENDX/ENVX/OUTX status, echo buffer with 8-tap FIR/feedback (ESA/EDL/EFB/
  EVOL/EON/FLG echo-write), and soft reset/mute. Exact 32-clock pipeline
  ordering, the 5-sample KON delay and the documented echo/FIR overflow quirks
  are still approximated.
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

- `tests/test_snes_audio.cpp` (6 tests):
  - synthetic BRR voice through the full S-DSP (loop, pitch, gain, envelope,
    stereo output) and independent music/effects bus gains;
  - full-scale alternating one-block loop at fractional pitch checked against
    Gaussian/boundary-crossing reference outputs (regression for the half-scale
    linear DSP and the Mega Man X charged-shot sample);
  - End+Mute BRR header immediate voice silencing regression;
  - synthetic SPC700 program uploaded through the IPL port handshake,
    executed by the SPC700, writing a marker to `$2140` (host `$2140` read);
  - index-first IPL upload with APU cycles advancing between the `$2140`
    index write and `$2141` data write (regression for the MK3/UMK3
    interpreter boot handshake);
  - APU CONTROL input-latch reset direction (SPC->main output latches
    preserved while timer 0 increments).
- `tests/test_snes_jit.cpp` (5 tests): Super Mario World 400-frame JIT vs
  reference interpreter differential (pixel-identical framebuffers, identical
  WRAM, 11,974 IPL bytes, 0 compile failures, active audio); current 69
  `snestests` pass (final measured values are recorded in `docs/TESTING.md` and
  `docs/SNES_GAMES.md`).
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
- Numeric WAV captures in this section that predate the full-scale BRR/Gaussian DSP fix
  are historical: their voice levels are about half the current output (the
  mixer/audio-option/channel-effect evidence is unchanged). Post-fix
  headless comparisons against Snes9x 1.63:
  - Mega Man X 8,900-frame charged-shot script (`8600:200:0x0100,
    8700:100:0x4000` vs baseline): full WAV 44.1 kHz peak 16,024 / RMS
    1,322.5 (baseline RMS 1,315.8), 0 dropped, vs Snes9x 32,040 Hz peak
    18,103 / RMS 1,339.3 (ratio 0.99). Isolated Y-difference (charged-shot SFX
    minus baseline): aligned charge-loop window ratio 1.00 with matching
    spectral bands; shot-attack window ratio 0.93-0.95 with matching band
    energy within ~0.02 once the ~35 ms frontend input offset is removed.
    The reported different charged-shot timbre was traced to the half-scale
    BRR path, linear interpolation holding the last sample across block
    boundaries (the shot is a one-block loop at high pitch), the missing
    Gaussian kernel and the missing End+Mute mute; all are fixed by the DSP
    update and guarded by the golden Gaussian-loop test.
  - MK1 4,200 frames: ours 70.10 s peak 8,241 / RMS 792.4 vs Snes9x 69.97 s
    peak 8,202 / RMS 785.2 (ratio 1.01); sound queue/announcer drain.
  - MK2 5,400 frames: ours 90.14 s peak 24,758 / RMS 2,530.8, 0 dropped vs
    Snes9x 89.85 s peak 30,273 / RMS 2,495.6 (ratio 1.01); event timing aligns.
  - MK3 5,800 frames: ours 96.80 s peak 32,768 / RMS 2,710.3 (full-scale peak
    like Snes9x) vs Snes9x 96.51 s peak 32,768 / RMS 2,741.5 (ratio 0.99).
  - UMK3 4,500 frames: ours 75.11 s peak 23,212 / RMS 2,261.4, nonzero 83.3%
    vs Snes9x 74.87 s peak 22,975 / RMS 2,246.8 (ratio 1.01).
  Remaining differences are resampler/host-rate (44.1 kHz linear vs 32,040 Hz
  Snes9x), exact pipeline/KON/echo timing and waveform-level phase, not gross
  level/timbre.
- Current Super Metroid PAL 11,500-frame Ceres-station run produced 229.98 s
  stereo 44.1 kHz WAV in JIT (peak L/R 9,061/8,476, RMS L/R 1,129.76/1,093.46,
  9,466,730/10,142,074 non-zero frames, 0 clipping, 0 dropped; `--interp` peak
  9,089/8,453, RMS 1,131.11/1,093.83, 0 dropped); audio starts after the
  initial boot logos and stays active through title/select/intro/gameplay.
  Snes9x audio comparison is still not done.

## Not implemented / approximate (planned)

- S-DSP accuracy: exact 32-clock pipeline timings, KON/KOFF 1-2 sample latch
  quirks, exact echo/FIR overflow and address-delay behavior, exact envelope
  phase alignment, and hardware waitstates/TEST crashes.
- Snes9x audio accuracy: exact 32-clock DSP pipeline, resampler quality
  (44.1 kHz linear/cubic default vs Snes9x 32,040 Hz Gaussian), waveform-level
  validation across the wider SNES library, and per-title audio comparisons.
  The platform remains planned until PPU and audio accuracy evidence is
  complete (`docs/SNES_GAMES.md`).
