#include "media/audio.hpp"
#include <windows.h>
#include <xaudio2.h>
#include <wrl/client.h>
#include <cstdio>

namespace media {
struct AudioOutput::Impl {
    Microsoft::WRL::ComPtr<IXAudio2> engine;
    IXAudio2MasteringVoice* master = nullptr;
    IXAudio2SourceVoice* voice = nullptr;
    bool com = false;
    std::array<decltype(wire::Audio::pcm), wire::Audio::capacity> ring{};
    unsigned next = 0;
    uint64_t movieFrames = 0;

    HRESULT open(uint32_t rate) {
        auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        com = SUCCEEDED(hr);
        if (!com && hr != RPC_E_CHANGED_MODE)
            return hr;
        hr = XAudio2Create(&engine);
        if (FAILED(hr))
            return hr;
        hr = engine->CreateMasteringVoice(&master);
        if (FAILED(hr))
            return hr;
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, rate, rate * 4, 4, 16, 0};
        hr = engine->CreateSourceVoice(&voice, &format);
        if (FAILED(hr))
            return hr;
        return voice->Start();
    }
    ~Impl() {
        if (voice)
            voice->DestroyVoice();
        if (master)
            master->DestroyVoice();
        engine.Reset();
        if (com)
            CoUninitialize();
    }
    XAUDIO2_VOICE_STATE state() const {
        XAUDIO2_VOICE_STATE s{};
        voice->GetState(&s);
        return s;
    }
    bool submit(std::span<const int16_t> pcm, bool last) {
        XAUDIO2_BUFFER buffer{};
        buffer.Flags = last ? XAUDIO2_END_OF_STREAM : 0;
        buffer.pAudioData = reinterpret_cast<const BYTE*>(pcm.data());
        buffer.AudioBytes = static_cast<UINT32>(pcm.size_bytes());
        return SUCCEEDED(voice->SubmitSourceBuffer(&buffer));
    }
};
AudioOutput::AudioOutput(bool enabled, uint32_t rate) {
    if (!enabled)
        return;
    impl = std::make_unique<Impl>();
    auto hr = impl->open(rate);
    if (FAILED(hr)) {
        std::fprintf(stderr, "GMV: audio output unavailable (0x%08lx)\n", static_cast<unsigned long>(hr));
        impl.reset();
    }
}
AudioOutput::~AudioOutput() = default;
uint32_t AudioOutput::queue(const wire::Audio& block) {
    if (!impl)
        return 0;
    // XAudio2 consumes buffers in order. Never overwrite the device's
    // current buffer or hand it an address in the shared IPC section.
    const auto count = impl->state().BuffersQueued;
    if (count >= wire::Audio::capacity)
        return count;
    auto& pcm = impl->ring[impl->next];
    pcm = block.pcm;
    if (!impl->submit(pcm, false)) {
        std::fprintf(stderr, "GMV: audio output stopped\n");
        impl.reset();
        return 0;
    }
    impl->next = (impl->next + 1) % wire::Audio::capacity;
    return count + 1;
}
void AudioOutput::startMovie(std::span<const int16_t> track) {
    if (!impl || track.empty())
        return;
    if (impl->submit(track, true))
        impl->movieFrames = track.size() / 2;
    else
        std::fprintf(stderr, "GMV: failed to queue movie audio\n");
}
void AudioOutput::finishMovie() {
    // The last video PTS marks the start of the last frame. Allow the AAC
    // tail to drain, but never block the game on a disconnected endpoint.
    const auto until = GetTickCount64() + 200;
    while (impl && impl->state().BuffersQueued && GetTickCount64() < until)
        Sleep(2);
}
uint64_t AudioOutput::played() const {
    if (!impl)
        return 0;
    const auto state = impl->state();
    // XAudio2 resets SamplesPlayed at END_OF_STREAM. The movie has
    // exactly one submitted buffer and we never flush it during playback.
    if (impl->movieFrames && !state.BuffersQueued)
        return impl->movieFrames;
    return state.SamplesPlayed;
}
} // namespace media
