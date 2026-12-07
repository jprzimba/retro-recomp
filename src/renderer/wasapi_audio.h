#pragma once
#include "hardware/audio/audio_mixer.h"
#include <atomic>
#include <string>
#include <thread>
#include <windows.h>

namespace md {

class WasapiAudio {
public:
    ~WasapiAudio();
    bool start(AudioMixer* mixer, bool enabled);
    void stop();
    bool running() const { return running_.load(); }
    const std::string& error() const { return error_; }

private:
    void threadProc();
    AudioMixer* mixer_ = nullptr;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> running_{false};
    std::string error_;
};

} // namespace md
