#include "renderer/wasapi_audio.h"
#include "common/log.h"
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <vector>
#include <cstdio>
#include <cstring>

namespace RetroRecomp {
namespace {
template <typename T>
void safeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}
}

WasapiAudio::~WasapiAudio() { stop(); }

bool WasapiAudio::start(AudioMixer* mixer, bool enabled) {
    if (!enabled) return false;
    mixer_ = mixer;
    stop_.store(false);
    underrunFrames_.store(0);
    // Prime the ring with a small cushion so the first callbacks never find it
    // empty while the emulation thread is still producing its first frames.
    if (mixer_) {
        static const s16 kSilence[2048 * 2]{};
        for (int i = 0; i < 4; ++i) mixer_->push(kSilence, 2048);
    }
    thread_ = std::thread([this] { threadProc(); });
    for (int i = 0; i < 200 && !running_.load() && error_.empty(); ++i) Sleep(5);
    if (!error_.empty()) {
        if (thread_.joinable()) thread_.join();
        return false;
    }
    return running_.load();
}

void WasapiAudio::stop() {
    stop_.store(true);
    if (thread_.joinable()) thread_.join();
    running_.store(false);
}

void WasapiAudio::threadProc() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        error_ = "CoInitializeEx failed";
        return;
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* client = nullptr;
    IAudioRenderClient* render = nullptr;
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    auto fail = [&](const char* msg, HRESULT code) {
        char buf[192];
        std::snprintf(buf, sizeof buf, "%s (0x%08lX)", msg, static_cast<unsigned long>(code));
        error_ = buf;
        running_.store(false);
        if (event) CloseHandle(event);
        safeRelease(render);
        safeRelease(client);
        safeRelease(device);
        safeRelease(enumerator);
        CoUninitialize();
    };

    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                          __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr)) {
        fail("MMDeviceEnumerator creation failed", hr);
        return;
    }
    hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    if (FAILED(hr)) {
        fail("No default audio endpoint", hr);
        return;
    }
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
    if (FAILED(hr)) {
        fail("IAudioClient activation failed", hr);
        return;
    }

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = kAudioSampleRate;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = static_cast<WORD>(wfx.nChannels * wfx.wBitsPerSample / 8);
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                            AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                                AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                            1000000, 0, &wfx, nullptr);
    if (FAILED(hr)) {
        fail("IAudioClient::Initialize failed", hr);
        return;
    }
    hr = client->SetEventHandle(event);
    if (FAILED(hr)) {
        fail("SetEventHandle failed", hr);
        return;
    }
    hr = client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render));
    if (FAILED(hr)) {
        fail("IAudioRenderClient service failed", hr);
        return;
    }

    UINT32 bufferFrames = 0;
    if (FAILED(client->GetBufferSize(&bufferFrames))) {
        fail("GetBufferSize failed", E_FAIL);
        return;
    }

    // Prime with silence to avoid an immediate underrun.
    BYTE* data = nullptr;
    if (SUCCEEDED(render->GetBuffer(bufferFrames, &data)) && data) {
        std::memset(data, 0, bufferFrames * wfx.nBlockAlign);
        render->ReleaseBuffer(bufferFrames, 0);
    }
    if (FAILED(client->Start())) {
        fail("IAudioClient::Start failed", E_FAIL);
        return;
    }

    running_.store(true);
    std::vector<s16> scratch(bufferFrames * 2);
    while (!stop_.load()) {
        DWORD wait = WaitForSingleObject(event, 100);
        if (stop_.load()) break;
        if (wait != WAIT_OBJECT_0) continue;
        UINT32 padding = 0;
        if (FAILED(client->GetCurrentPadding(&padding))) break;
        UINT32 avail = bufferFrames - padding;
        if (!avail) continue;
        UINT32 got = mixer_ ? mixer_->pull(scratch.data(), avail, true) : 0;
        if (got < avail) {
            underrunFrames_.fetch_add(avail - got);
            std::memset(scratch.data() + got * 2, 0, (avail - got) * 2 * sizeof(s16));
        }
        if (SUCCEEDED(render->GetBuffer(avail, &data)) && data) {
            std::memcpy(data, scratch.data(), static_cast<size_t>(avail) * wfx.nBlockAlign);
            render->ReleaseBuffer(avail, 0);
        }
    }

    client->Stop();
    CloseHandle(event);
    safeRelease(render);
    safeRelease(client);
    safeRelease(device);
    safeRelease(enumerator);
    CoUninitialize();
    running_.store(false);
}

} // namespace RetroRecomp
