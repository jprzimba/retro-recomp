#include "megadrive/hardware/audio/audio_mixer.h"
#include <algorithm>

namespace RetroRecomp {

void AudioMixer::reset() {
    write_.store(0, std::memory_order_relaxed);
    read_.store(0, std::memory_order_relaxed);
    std::memset(ring_.data(), 0, ring_.size() * sizeof(s16));
}

u32 AudioMixer::available() const {
    u32 w = write_.load(std::memory_order_acquire);
    u32 r = read_.load(std::memory_order_acquire);
    return (w - r) & (kRingFrames - 1);
}

bool AudioMixer::push(const s16* samples, u32 frames) {
    if (frames > kRingFrames) frames = kRingFrames;
    if (available() + frames > kRingFrames - 1) return false;
    u32 w = write_.load(std::memory_order_relaxed);
    for (u32 i = 0; i < frames; ++i) {
        u32 idx = (w + i) & (kRingFrames - 1);
        ring_[idx * 2] = samples[i * 2];
        ring_[idx * 2 + 1] = samples[i * 2 + 1];
    }
    write_.store(w + frames, std::memory_order_release);
    return true;
}

u32 AudioMixer::pull(s16* samples, u32 frames, bool fillSilence) {
    u32 avail = available();
    u32 n = std::min(frames, avail);
    u32 r = read_.load(std::memory_order_relaxed);
    float vol = volume_.load(std::memory_order_relaxed);
    for (u32 i = 0; i < n; ++i) {
        u32 idx = (r + i) & (kRingFrames - 1);
        samples[i * 2] = static_cast<s16>(std::clamp(ring_[idx * 2] * vol, -32768.0f, 32767.0f));
        samples[i * 2 + 1] = static_cast<s16>(std::clamp(ring_[idx * 2 + 1] * vol, -32768.0f, 32767.0f));
    }
    read_.store(r + n, std::memory_order_release);
    if (fillSilence && n < frames) {
        std::memset(samples + n * 2, 0, (frames - n) * 2 * sizeof(s16));
    }
    return n;
}

} // namespace RetroRecomp
