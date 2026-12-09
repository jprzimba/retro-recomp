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
- the eight FM operator connections (phase modulation) with operator 1 feedback
- operator total level and an envelope with hardware-derived rates: the rate value
  (0-31) doubles the envelope period every four steps, so rate 31 sweeps the whole
  attenuation range in ~127 samples and rate 7 takes ~8000 samples (13-bit
  operator output)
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
- Five FM channels carry the music in the story/title scenes (channels 1-5); the
  driver does not touch the PSG or the FM DAC. Per-channel RMS after the key-on
  and envelope fixes is `609/8706/5523/5561/6025` (channels 1-5) in the intro.
- YM/PSG output is audible and non-silent, but has not been compared against
  reference recordings; envelopes, LFO and FM interconnection remain
  approximations.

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
