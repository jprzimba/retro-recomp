#pragma once
// Platform-neutral lock-free stereo sample ring feeding the shared WASAPI
// output thread. Used by both the Mega Drive and SNES hosts.
#include "common/types.h"
#include <array>
#include <atomic>
#include <cstring>

namespace RetroRecomp {

class AudioMixer {
public:
    static constexpr u32 kRingFrames = 16384;
    void reset();
    // Push interleaved stereo samples; returns false if the ring is full.
    bool push(const s16* samples, u32 frames);
    // Pull up to `frames`; returns frames actually read. Missing samples are
    // filled with silence if `fillSilence` is true.
    u32 pull(s16* samples, u32 frames, bool fillSilence = true);
    u32 available() const;
    void setVolume(float v) { volume_ = v; }
    float volume() const { return volume_; }

private:
    std::array<s16, kRingFrames * 2> ring_{};
    std::atomic<u32> write_{ 0 };
    std::atomic<u32> read_{ 0 };
    std::atomic<float> volume_{ 1.0f };
};

} // namespace RetroRecomp
