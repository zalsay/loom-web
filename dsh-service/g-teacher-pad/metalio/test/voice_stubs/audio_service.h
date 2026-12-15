#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>

class AudioService {
public:
    enum class LocalPcmResult { Ok, Busy, Invalid, NoMemory, Empty, Cancelled };
    struct PsrFree { void operator()(int16_t* pcm) const { std::free(pcm); } };
    using LocalPcm = std::unique_ptr<int16_t[], PsrFree>;
    struct LocalCapture {
        LocalPcm pcm;
        size_t samples = 0;
    };
    using LocalIsHeld = bool (*)(void*);
    static constexpr int kLocalCaptureRate = 16000;
    static constexpr int kLocalPlaybackRate = 24000;
    static constexpr size_t kLocalCaptureMaxSeconds = 8;
    static constexpr size_t kLocalPlaybackMaxBytes = 576000;

    LocalPcmResult BeginLocalCapture(LocalIsHeld held, void* context);
    void StopLocalCapture();
    bool IsLocalCapturing();
    LocalPcmResult TakeLocalCapture(LocalCapture& capture);
    LocalPcmResult PlayLocalPcm(const uint8_t* pcm, size_t bytes);
    LocalPcmResult PlayLocalPcm(LocalPcm pcm, size_t bytes);
    bool IsLocalPlaying();
    void CancelLocalPcm();
};
