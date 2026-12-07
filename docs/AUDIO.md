# Audio

## Subsystems

```
Z80 sound driver ── writes YM2612 registers / PSG
                         │
       68000 writes ─────┤
                         ▼
                  YM2612 + PSG
                         │
                  AudioMixer ring (48 kHz stereo s16)
                         │
                    WASAPI thread
                         ▼
                     speakers
```

## YM2612

Implemented register interface and a simplified six-channel, four-operator FM
engine:

- channel frequency/block, algorithm, feedback, stereo pan
- operator total level and envelope approximation
- key on/off
- DAC mode on channel 6 (register `$2A`/`$2B`)
- timer A/B counters and status bits
- sine waveform

Not implemented or approximate:

- exact envelope rate tables and key scaling
- LFO pitch/amplitude modulation depth tables
- precise phase increment and sample-rate conversion
- SSG-EG, CSM, channel 3 special modes
- cycle-accurate timer behavior and Z80 IRQ timing

The generated waveform is therefore functional but **not validated** as an
accurate reproduction of the Shinobi III soundtrack.

## PSG (SN76489)

Three square-wave tone channels and a noise channel with 4-bit attenuation and
volume register updates. The noise LFSR and periods are approximations. Stereo is
dual-mono, as on the original hardware (the PSG is mono).

## Mixer

`AudioMixer` is a power-of-two stereo ring (8192 frames) with atomic read/write
indices. The emulation thread pushes per-scanline samples; the WASAPI thread pulls
and applies master volume. If the ring is full, samples are dropped and counted.
If the consumer underruns, silence is inserted.

## WASAPI

- Shared mode, 48 kHz, 16-bit stereo
- Event-driven rendering with a 200 ms requested buffer
- Default endpoint, COM initialized on the audio thread
- Audio failure is non-fatal: the game continues muted and logs the error

## Current status

- The launcher creates the audio stream and the game loop runs at the paced frame
  rate.
- The Z80 driver is uploaded and starts successfully.
- YM/PSG output has not been compared against reference recordings; timers and
  driver handshakes remain a compatibility risk.

## Tests

Audio DSP has no automated golden-reference test yet. The mixer ring and WASAPI
initialization are exercised by running the game. A future test should feed known
YM register writes and compare spectral output against a documented reference.

## Remaining work

1. Implement accurate YM2612 envelope/LFO tables.
2. Validate Z80 timer IRQs and driver startup.
3. Capture and compare known sound effects and music.
4. Add underrun/overflow diagnostics to the launcher.
