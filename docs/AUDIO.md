# Audio

## Subsystems

```
Z80 sound driver ── writes YM2612 registers / PSG
                         │
       68000 writes ─────┤
                         ▼
                  YM2612 + PSG
                         │
                  AudioMixer ring (44.1 kHz stereo s16)
                         │
                    WASAPI thread
                         ▼
                     speakers
```

## YM2612

Implemented register interface and a simplified six-channel, four-operator FM
engine:

- banked register file: bank 0 (ports `$4000/$4001`) for channels 1-3 and bank 1
  (ports `$4002/$4003`) for channels 4-6. Operator registers use the hardware
  `S1, S3, S2, S4` order (offsets 0, 8, 4, 12 within each `$10` block) and the
  frequency/algorithm/pan registers are also banked per channel.
- channel frequency/block, algorithm, feedback, stereo pan
- the eight FM operator connections (phase modulation) with operator 1 feedback;
  algorithm 6 routes operator 1 into both operators 2 and 3
- operator total level and an envelope with hardware-derived rates: the rate value
  (0-31) doubles the envelope period every four steps, so rate 31 sweeps the whole
  attenuation range in ~128 samples and rate 7 takes ~8000 samples
- exponential attenuation (0.09375 dB per envelope step, 0.75 dB per total-level
  step, 96 dB range) with a 14-bit operator output; a linear attenuation curve
  breaks the level balance of every hardware patch
- key on/off with the documented channel field in register `$28`: bits 7-4 select
  the operators (S1..S4) and bits 2-0 select the channel using 0,1,2 for channels
  1-3 and 4,5,6 for channels 4-6 (3 and 7 are not channel selectors)
- DAC mode on channel 6 (register `$2A`/`$2B`)
- timer A/B counters and status bits
- sine waveform, 44.1 kHz phase increment (a 440 Hz test tone is checked by
  `test_audio.cpp`)
- soft-knee output limiter to avoid the hard clipping that made dense passages
  sound distorted
- key retrigger keeps the operator phase and envelope if the operator is already
  sounding, so repeated notes do not click
- DAC register `$2A` writes are captured per line in a small FIFO and distributed
  across that line's output samples instead of collapsing to the last value;
  0x80 is treated as the unsigned midpoint and key-off mutes the channel

The register layout and key-on mapping were previously wrong (single register
bank, operator and per-channel registers read from bank 0, and `S2`/`S3`
swapped), which made the driver's writes land on the wrong operators and left
channels detuned, silent or harsh. That is fixed; the audio probe reports
non-zero peak/RMS with a tonal spectrum (zero-crossing rate around 3-6 kHz) for
the story, title and gameplay scenes.

The register `$28` channel field was also decoded linearly. Shinobi III's driver
keys channel 4 with code 4 and channel 5 with code 5, so the old decode shifted
every upper channel up by one: channel 4 was never keyed on and channel 5's part
was routed to channel 6 (which the driver leaves in DAC mode and therefore
silent). Fixing the decode restored a whole melodic/percussive layer; the audio
probe now reports key-on counts `192,196,146,142,197,0` instead of
`192,196,146,0,142,197`.

Percussive patches were also collapsing into 3 ms clicks because every envelope
phase advanced 1-2 attenuation steps per sample regardless of its rate register.
Rates now follow the hardware's "period doubles every four rate steps" rule, so a
decay-rate 8 note lasts ~90 ms instead of 3 ms and the percussion is audible.

The operator attenuation curve was linear (`(127-att)/127`). The chip attenuates
exponentially (0.75 dB per total-level step, 0.09375 dB per envelope step), so a
linear curve made quiet operators much louder than programmed and loud ones
slightly quieter, flattening every patch and burying the drum/bass lines under the
chord voices. Attenuation is now exponential over a 96 dB range with a 2x make-up
gain feeding the soft limiter. Expect the mix to sit ~8 dB lower than the previous
build after that correction; raise the in-game volume if needed.

## Reference comparison (Kega Fusion 3.64)

Kega Fusion is installed on the development machine, so a recording of the Round 1
stage music can be captured automatically and compared numerically:

- `build/fusion_stage_capture.ps1` launches `Fusion.exe <rom> -gen -usa`, waits out
  the story, presses Start with `SendInput`, triggers *Sound → Log WAV File*
  (menu id 40067) with a `WM_COMMAND`, records ~25 s and stops.
- `build/bands.py` and `build/spectrum.py` compare fixed music windows
  (alignment-independent) and `build/align_audio.py` aligns the two by a
  log-frequency spectrogram.

The first measurement showed our render with a spectral centroid of **1740 Hz**
against Fusion's **4377 Hz**, with 5x less 4-9 kHz energy: the FM was far too dull
and mid-heavy. Two calibrations fixed most of it (same music window, same metric):

| | Fusion | before | after |
|---|---|---|---|
| centroid | 4377 Hz | 1740 Hz | 4339 Hz |
| high (4-9 kHz) | 0.168 | 0.034 | 0.183 |
| air (9-20 kHz) | 0.160 | 0.022 | 0.153 |
| mid (1.5-4 kHz) | 0.204 | 0.420 | 0.265 |
| sub+bass | 0.280 | 0.320 | 0.211 |

- **Modulator phase scale** raised from 1024 to 6144 phase units per full-scale
  modulator output (~3 cycles of phase deviation), matching Fusion's brightness.
- **Envelope increments** halved again (the rates were still about twice as fast
  as the hardware), which restores sustain energy in the bass.

Still open: the deep low end is ~2 dB shy of the reference and the chip's
9 kHz+ alias/quantisation character is not reproduced (our synthesis is clean at
44.1 kHz). The reference recordings are not committed (they are a derivative of
copyrighted audio).

Not implemented or approximate:

- exact envelope rate tables and key scaling (the implemented rates are a
  documented-period approximation without key scaling)
- LFO pitch/amplitude modulation depth tables
- SSG-EG, CSM, channel 3 special modes
- cycle-accurate timer behavior and Z80 IRQ timing
- the YM2612's internal DAC/filter response (the make-up gain and soft limiter
  are a loudness/headroom choice, not a hardware model)

The generated waveform is therefore functional but **not validated** as an
accurate reproduction of the Shinobi III soundtrack.

## PSG (SN76489)

Three square-wave tone channels and a noise channel with 4-bit attenuation and
volume register updates. The latch format (`1ccT dddd`) and the per-sample phase
increment now follow the SN76489 timing, so tone periods produce the expected
pitch. The noise LFSR and periods are approximations. Stereo is dual-mono, as on
the original hardware (the PSG is mono).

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
  PSG or the FM DAC. Per-channel RMS in the intro is about
  `344/1368/1124/1063/1181` (channels 1-5).
- The spectral balance now tracks a Fusion 3.64 recording of the Round 1 stage
  music (centroid 4339 Hz vs 4377 Hz); the remaining gap is the deep low end
  (~2 dB) and the chip's alias/quantisation character.
- Timbre is still an approximation: no LFO, no SSG-EG, no key scaling and the
  operator interconnection follows the documented algorithms without the exact
  chip timing.

## Tests

`tests/test_audio.cpp` checks that:

- bank 0 operator registers (channels 1-3) and bank 1 registers (channels 4-6)
  each produce non-silent output after key-on, so a bank regression cannot make
  the mixer silent again;
- the register `$28` channel field decodes as 0,1,2/4,5,6 (code 3 keys nothing)
  and only the selected operators start;
- a percussive patch (sustain level 15, decay rate 8) is still audible after the
  attack, i.e. the envelope honours its rate instead of collapsing to a click;
- the PSG latch/volume path produces a square wave with multiple transitions.

`mdtool boot` accepts `MD_AUDIO_PROBE=1`, which drains the mixer each frame and
prints peak/RMS/non-zero sample counts plus the largest sample-to-sample delta
and the number of discontinuities above 12000 (`clicks`). It also prints per
channel key-on counts, pan, algorithm, RMS and peak, the YM register write
histogram, and the Z80 I/O port histogram (the Shinobi III driver makes no PSG
accesses). `MD_AUDIO_CHANNELS=1` adds the full operator parameter table per
channel. This is the quickest way to check that the emulated audio path is alive,
which channels carry a part and whether an instrument is being lost, without a
real output device. `MD_NO_DAC=1` mutes the FM channel-6 DAC path for A/B tests.

## Remaining work

1. Implement accurate YM2612 envelope/LFO tables and the real 8-algorithm
   operator interconnection.
2. Validate Z80 timer IRQs and driver startup.
3. Capture and compare known sound effects and music.
4. Add underrun/overflow diagnostics to the launcher.
