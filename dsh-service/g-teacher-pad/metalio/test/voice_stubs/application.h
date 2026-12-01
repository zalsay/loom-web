#pragma once

#include "audio_service.h"

#include <functional>

enum DeviceState { kDeviceStateIdle, kDeviceStateListening, kDeviceStateSpeaking };

class Application {
public:
    static Application& GetInstance();
    AudioService& GetAudioService();
    bool IsBootReady() const;
    bool IsXiaozhiVoiceActive() const;
    DeviceState GetDeviceState() const;
    void EnsureAudioServiceRunning();
    void Schedule(std::function<void()> callback);
};
