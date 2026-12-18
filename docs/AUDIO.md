# Audio

**Scope.** This document covers audio for Retro Recomp's Sega Mega Drive
platform: the YM2612 and SN76489 PSG chips, the Z80 sound driver that
programs them, and the host mixer/WASAPI path they feed. The YM2612/PSG
models are Mega Drive-specific; the mixer and WASAPI host pattern is the
part future platforms are expected to reuse, with their own chip models and
evidence.

## Subsystems

```
Z80 sound driver ──> writes YM2612 registers / PSG
                         │
       68000 writes ─────┤
                         ▼
                  YM2612 + PSG
                         │
                  AudioMixer ring (44.1 kHz stereo s16)
                         │
                    WASAPI thread
                         │
                     speakers
```

## YM2612

Implemented register interface and a six-channel, four-operator FM engine:

- banked register file: bank 0 (ports `$4000/$4001`) for channels 1-3 and bank 1
  (ports `$4002/$4003`) for channels 4-6. Operator registers use the hardware
  `S1, S3, S2, S4` order (offsets 0, 8, 4, 12 within each `$10` block) and the
  frequency/algorithm/pan registers are also banked per channel.
- channel frequency/block, algorithm, feedback, stereo pan, key on/off.
- the eight FM algorithms follow the hardware connections as implemented by
  Genesis Plus GX (`setup_connection`). Two of them were previously wrong:
  algorithm 4 is `(O1→O2) + (O3→O4)` with carriers O2 and O4, and algorithm 6 is
  `(O1→O2) + O3 + O4` with carriers O2, O3 and O4 (operator 1 must not modulate
  operator 3). Algorithm 6 was routed as if it were algorithm 4's modulator set,
  which over-modulated the third carrier.
- operator 1 self-feedback: the chip adds `(prev0 + prev1) >> (10 - FB)` to the
  10-bit sine index, and FB = 0 disables feedback. The previous model used
  `fb * 2^(FB-1)` in 24-bit phase units, which was 64 times too weak at every
  depth; feedback is what gives many lead and bass patches their brightness.
- the hardware envelope generator: increment table, rate-select and rate-shift
  tables transcribed from Genesis Plus GX/MAME (verified against the discrete
  YM2612). The shared 12-bit `eg_cnt` advances at the chip's internal sub-rate
  `clock/144/3` (17755.7 Hz) through a fractional accumulator, skips zero, and
  drives attack (`volume += (~volume * inc) >> 4`), decay to the sustain level,
  sustain and release (`volume += inc`). Key-on enters attack/decay/sustain or
  release exactly like the chip (including the `AR + KSR >= 94` instant-attack
  case), and key scale follows the block/fnum keycode.
- exponential attenuation: 0.09375 dB per envelope step (32 steps = 3 dB, 1024
  steps = 96 dB) and 0.75 dB per total-level step, with a 14-bit operator output.
  A linear attenuation curve breaks the level balance of every hardware patch.
- 1024-entry sine table sampled at odd half-steps,
  `sin((2i+1)·π/1024)` (the real chip's non-standard sinus), with linear
  interpolation of the phase fraction. The old 256-entry nearest-neighbour table
  quantised the waveform coarsely.
- phase modulation scale: a modulator's 13-bit output is halved before it is
  added to the carrier's sine index (`kModScale = 8192` in our 24-bit phase
  units); operator 1's feedback input is not halved, matching `op_calc` vs
  `op_calc1`.
- timers A and B run at the chip sample rate (`clock/144`) instead of the output
  sample rate, with hardware reload semantics (`Timer A = 1024 - TA`, `Timer B = (256 - TB) * 16`),
  load bits, and status flags that are only latched when the matching
  IRQ-enable bit is set. Reading the status port leaves latched flags intact;
  the matching reset bit in `$27` clears the flag and self-clears while the
  timer keeps running. Previously the timers were tied to the 44.1 kHz output
  rate, so timer-driven music and status-polling loops ran at the wrong speed,
  and status reads cleared latched flags, stalling Ambition of Caesar's timer-B
  sequencer.
- DAC mode on channel 6 (registers `$2A`/`$2B`), with writes captured per line in
  a small FIFO and distributed across that line's samples.
- a soft-knee output limiter instead of hard clipping.

The register layout and key-on mapping were previously wrong (single register
bank, operator and per-channel registers read from bank 0, and `S2`/`S3`
swapped), which made the driver's writes land on the wrong operators and left
channels detuned, silent or harsh. That is fixed.

The register `$28` channel field was also decoded linearly. Shinobi III's driver
keys channel 4 with code 4 and channel 5 with code 5, so the old decode shifted
every upper channel up by one: channel 4 was never keyed on and channel 5's part
was routed to channel 6 (which the driver leaves in DAC mode and therefore
silent). Fixing the decode restored a whole melodic/percussive layer.

Percussive patches were also collapsing into 3 ms clicks because every envelope
phase advanced 1-2 attenuation steps per sample regardless of its rate register.
The hardware rate tables above replaced that model; a decay-rate 8 note now
lasts ~90 ms and a slow decay-rate 4 bass note keeps its body for seconds.

## Reference comparison (Kega Fusion 3.64)

Kega Fusion 3.64 is installed on the development machine, so Round 1 stage music
is captured and compared numerically (never by ear):

- `build/fusion_stage_capture2.ps1` launches `Fusion.exe <rom> -gen -usa`,
  starts *Sound → Log WAV File* (menu id 40067) through `WM_COMMAND`, waits out
  the story, presses Start with `SendInput`, records ~40 s and stops.
- `build/final_match.py` aligns the two recordings and reports band metrics.
  The capture is `build/fusion_stage2.wav` (26.77 s stereo, not committed); our
  render is produced by
  `MD_INPUT_SCRIPT="3771:128:1" MD_AUDIO_WAV=... retrotool boot "Shinobi III.bin" 8300`.

**Alignment.** The two recordings are aligned by two unambiguous features: the
music onset after Start (Fusion 63.62 s into the capture, ours 72.40 s) and the
3.7 s rest inside the theme (Fusion 95.07 s, ours 103.83 s). A fine search over
(start, tempo ratio) maximises the correlation of six band-energy envelopes and
finds ratio 1.0014, i.e. the two emulations run the same music at the same tempo.

**Content match.** At that warp the mean band-envelope correlation is 0.67
(sub 0.47, bass 0.56, lowmid 0.60, mid 0.52, high 0.92, air 0.96). Over the
coarse offset/ratio grid the mean is 0.31 (best other 0.54), so the aligned
correlation is a real peak, not a chance match. Envelopes are used because
per-frame spectra cannot match: the FM synthesis is a different (simplified)
implementation, so individual waveforms differ even when the notes do not.

**Spectral balance.** Over seven matched 4 s windows, mean absolute band level
difference (ours minus Fusion) is sub 0.7 dB, bass 0.9, lowmid 0.7, mid 0.6,
high 1.2, air 3.2. A fine-band comparison shows the residual shape: about 2 dB
low below 500 Hz and +2 to +3 dB above 11 kHz. The high-frequency excess is
consistent with rendering directly at 44.1 kHz (folded harmonics) instead of the
chip's ~53 kHz output rate with proper decimation; that has not been proven yet.
Power-weighted spectral centroid over the aligned section is 875 Hz (Fusion) vs
~1380 Hz (ours).

The earlier conclusion that our FM was "5x too dull" (centroid 1740 Hz vs
Fusion 4377 Hz) was confounded: it compared magnitude-weighted linear-bin
centroids of different musical windows of two recordings whose alignment was
unknown. Power-weighted centroids of matched windows are much closer, and the
band table above is the honest current measure. The "modulator phase scale
6144" and "2x make-up gain" values quoted in older revisions of this document
are obsolete: the scale is 8192 and the make-up gain was removed after it drove
the limiter into permanent compression.

Not implemented or approximate:

- LFO pitch/amplitude modulation (PMS/AMS) and the LFO-driven DT2 detune.
- SSG-EG, CSM and channel 3 special (per-operator frequency) mode.
- the YM2612's internal DAC and analog filter response; our operator runs
  directly at the 44.1 kHz output rate, so harmonics above 22 kHz fold back
  (unless High Quality Audio is enabled, below).
- per-channel output clamp and the hardware's channel `/2` scaling.
- the YM2612 IRQ line is not wired to the Z80 (the driver polls the status
  register, so this does not stop the music).

## Audio quality options (EXTRAS page)

- **High Quality Audio**: renders the FM operators at 2x the output rate (the
  phase increments are halved; the envelope generator and timers keep their own
  fractional accumulators, so their timing is unchanged) and decimates with a
  63-tap Kaiser-windowed sinc low-pass at `0.42 * sampleRate`. Against the Fusion
  capture of the Round 1 music this removes the folded high-frequency energy:
  mean absolute band difference drops from air 3.2 dB to 0.6 dB (high 1.2 to
  0.5 dB), and the power centroid moves from 1380 Hz to 778 Hz versus Fusion's
  875 Hz. It costs roughly twice the FM compute and is off by default.
- **Bass Boost**: an RBJ low-shelf biquad (+9 dB below 120 Hz, Q 0.707) on the
  final stereo mix, after the YM/PSG sum. Covered by a unit test that measures
  the ~9 dB lift at 60 Hz and the unchanged level at 4 kHz.

The generated waveform is functional and now close in band balance, but it is
**not validated** as an accurate reproduction of the Shinobi III soundtrack.

## PSG (SN76489)

Three square-wave tone channels and a noise channel with 4-bit attenuation and
volume register updates. The latch byte is `1 R2 R1 R0 D3..D0`: R2-R0 selects
000/010/100 = tone frequency, 001/011/101 = tone volume, 110 = noise control,
111 = noise volume — so bit 4 set means **volume**, clear means frequency
(inverted decoding once turned the driver's volume-15 silence writes into
period-15 writes and frequency writes into max-volume tones: a constant
7457 Hz whine under Sonic 2's title music). Tone/noise outputs are bipolar
(the console AC-couples the unipolar chip signal; unipolar output adds a
constant DC offset). The YM2612 DAC is likewise AC-coupled with a ~10 Hz
one-pole high-pass, so a held last sample decays to silence instead of
sitting as DC. The per-sample phase increment follows the SN76489 timing,
so tone periods produce the expected pitch. The tone counter is 10-bit: a
period register value of 0 wraps like 1024 and produces the lowest tone
(~109 Hz on the Mega Drive clock), not the highest (defect 68); the register
value itself is never mutated by sample generation. The noise LFSR and
periods are approximations. Stereo is dual-mono, as on the original hardware
(the PSG is mono).

## Mixer

`AudioMixer` is a power-of-two stereo ring (16384 frames, ~340 ms) with atomic
read/write indices. The emulation thread pushes per-scanline samples; the WASAPI
thread pulls and applies master volume. If the ring is full, samples are dropped
and counted.

The launcher also exposes separate music and effects volumes. Music scales FM
channels 1-4; effects scales FM channels 5-6, the DAC and the PSG. Shinobi III's
driver adds its effect key-ons to the last two FM channels, so this split follows
the driver's channel usage.
If the consumer underruns, silence is inserted.

## WASAPI

- Shared mode, 44.1 kHz, 16-bit stereo
- Event-driven rendering with a 100 ms requested buffer; `AUTOCONVERTPCM` lets the
  audio engine resample 44.1 kHz to the device mix rate when they differ
- The mixer ring is primed with an 8192-frame cushion so the first callbacks do
  not starve while the emulation thread is producing its first frames
- Default endpoint, COM initialized on the audio thread
- Audio failure is non-fatal: the game continues muted and logs the error
- The game stats line reports `audio_dropped` (ring overflow) and
  `audio_underrun` (silence inserted by the output thread)

## Current status

- WASAPI shared-mode output starts at 44.1 kHz and the mixer is drained without
  underruns (`audio_dropped=0` in the game stats).
- The Z80 driver is uploaded and starts successfully.
- Five FM channels carry the music (channels 1-5); the driver does not touch the
  PSG or the FM DAC in the tested scenes.
- Band-level balance against a Kega Fusion 3.64 capture of the same Round 1
  music is within ~1 dB from 20 Hz to 9 kHz (see the table above); the 9-20 kHz
  band is ~3 dB loud relative to Fusion.
- Timbre is still an approximation: no LFO, no SSG-EG, no per-channel hardware
  scaling and no native-rate rendering with decimation.

## Tests

`tests/test_audio.cpp` checks that:

- bank 0 operator registers (channels 1-3) and bank 1 registers (channels 4-6)
  each produce non-silent output after key-on, so a bank regression cannot make
  the mixer silent again;
- the register `$28` channel field decodes as 0,1,2/4,5,6 (code 3 keys nothing)
  and only the selected operators start;
- a percussive patch (sustain level 15, decay rate 8) is still audible after the
  attack, i.e. the envelope honours its rate instead of collapsing to a click;
- a slow decay keeps the note body loud seconds after key-on, which the old
  linear envelope model did not;
- algorithm 4 has carriers O2/O4 and only O1/O3 modulate (O1 must not reach O2's
  carrier partner directly), and algorithm 6 routes O1 into O2 but not O3;
- the timer A status flag appears after the hardware 1024 chip-sample period and
  only when its IRQ enable bit is set, and is cleared by the reset bit;
- reading the status port does not clear a latched timer flag, and writing the
  reset bit clears it and self-clears while the timer keeps running
  (`ym2612_status_read_keeps_timer_flag_until_reset_bit`);
- feedback at FB = 7 changes the waveform ~14x more than FB = 1, which fails for
  a 64x-too-weak feedback scale;
- a 220 Hz and a 440 Hz test tone cross zero the expected number of times, and
  DT1 detune changes the pitch;
- the PSG latch/volume path produces a square wave with multiple transitions.

`retrotool boot` accepts `MD_AUDIO_PROBE=1`, which drains the mixer each frame and
prints peak/RMS/non-zero sample counts plus the largest sample-to-sample delta
and the number of discontinuities above 12000 (`clicks`). It also prints per
channel key-on counts, pan, algorithm, RMS and peak, the YM register write
histogram, and the Z80 I/O port histogram. `MD_AUDIO_CHANNELS=1` adds the full
operator parameter table per channel. `MD_YM_SOLO=n` renders a single FM
channel. This is the quickest way to check that the emulated audio path is
alive, which channels carry a part and whether an instrument is being lost,
without a real output device. `MD_NO_DAC=1` mutes the FM channel-6 DAC path for
A/B tests.

## Remaining work

1. Native-rate rendering (or oversampling) with a proper decimation filter to
   remove the folded high-frequency energy.
2. Implement LFO (PMS/AMS/DT2), SSG-EG and CSM.
3. Wire the YM2612 IRQ line to the Z80 and verify interrupt-driven driver paths.
4. Capture and compare known sound effects and other rounds' music.
5. Add underrun/overflow diagnostics to the launcher.
