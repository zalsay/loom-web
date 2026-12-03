#include "power_policy.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace {
bool pa_on;
int acquired, released;
Clock::time_point last_write, power_released;
}

namespace pwr {
uint8_t need_ref[static_cast<int>(PowerNeed::kCount)]{};
DeviceState device_state = kDeviceStateIdle;
bool shutdown_requested = false;
}

void power_hw_pa_set(bool on) { pa_on = on; }
#include "power_policy.inc"

PowerPolicy& PowerPolicy::GetInstance() {
    static PowerPolicy policy;
    return policy;
}
void PowerPolicy::Acquire(PowerNeed need) {
    assert(need == PowerNeed::LocalPlayback && !NeedHeld(need));
    ++pwr::need_ref[static_cast<int>(need)];
    UpdatePaLocked(pwr::Mode::AppIdle);
    assert(pa_on);
    ++acquired;
}
void PowerPolicy::Release(PowerNeed need) {
    assert(need == PowerNeed::LocalPlayback && NeedHeld(need) && pa_on);
    --pwr::need_ref[static_cast<int>(need)];
    UpdatePaLocked(pwr::Mode::AppIdle);
    assert(!pa_on);
    power_released = Clock::now();
    ++released;
}

void TestPolicy() {
    using pwr::Mode;
    auto check = [](Mode mode, bool want) {
        UpdatePaLocked(mode);
        assert(pa_on == want);
    };
    auto& local_need = pwr::need_ref[static_cast<int>(PowerNeed::LocalPlayback)];
    auto& keep_net = pwr::need_ref[static_cast<int>(PowerNeed::UiKeepNet)];
    assert(AllowsUserIdleStandbyLocked());
    check(Mode::AppIdle, false);
    check(Mode::NetActive, false);
    check(Mode::Full, true);
    pwr::device_state = kDeviceStateSpeaking;
    check(Mode::NetActive, true);
    pwr::device_state = kDeviceStateAudioTesting;
    check(Mode::NetActive, true);
    pwr::device_state = kDeviceStateIdle;
    local_need = 1;
    assert(!AllowsUserIdleStandbyLocked());
    check(Mode::AppIdle, true);
    check(Mode::NetActive, true);
    check(Mode::StandbyUi, false);
    pwr::shutdown_requested = true;
    check(Mode::AppIdle, false);
    pwr::shutdown_requested = false;
    keep_net = 1;
    check(Mode::NetActive, false); // Translation page still owns the hardware state.
    keep_net = local_need = 0;
    check(Mode::NetActive, false);
}

class AudioService {
public:
    static constexpr int kLocalPlaybackRate = 24000;
    enum Action { Normal, CancelInWrite, StopInWrite, Factory };
    explicit AudioService(Action a) : action(a) {
        if (action == Factory) {
            audio_playback_queue_.push_back(std::make_unique<Task>(Task{{1}}));
        } else {
            local_reply_samples_ = action == Normal ? 480 : 720;
            local_reply_ = std::make_unique<int16_t[]>(local_reply_samples_);
        }
    }
    void AudioOutputTask();
    bool IsLocalPlaying();
    void Stop() {
        std::lock_guard<std::mutex> lock(audio_queue_mutex_);
        service_stopped_ = true;
        CancelLocked();
    }
    int WriteCount() const { return writes; }
    bool Completed() const { return wrote_last_frame.load(); }

private:
    struct Codec { int output_sample_rate() const { return 16000; } } fake_codec;
    Codec* codec_ = &fake_codec;
    struct Task { std::vector<int16_t> pcm; };
    struct Resampler {
        void Configure(int source, int dest) { assert(source == 24000 && dest == 16000); }
        size_t GetOutputSamples(size_t n) const { return n * 2 / 3; }
        void Process(const int16_t* in, size_t frames, int16_t* out) {
            std::copy_n(in, GetOutputSamples(frames), out);
        }
    } local_output_resampler_;

    void CancelLocked() {
        ++local_reply_epoch_;
        local_reply_.reset();
        local_reply_samples_ = local_reply_offset_ = 0;
        audio_queue_cv_.notify_all();
    }
    void WriteAudioData(std::vector<int16_t>& frame) {
        std::lock_guard<std::mutex> lock(audio_queue_mutex_);
        assert(audio_write_in_flight_);
        if (action == Factory) {
            assert(!local_write_in_flight_ && !pa_on && frame.size() == 1);
        } else {
            assert(local_write_in_flight_ && pa_on && "local PCM reached codec while PA was off");
            assert(frame.size() == 160);
        }
        ++writes;
        last_write = Clock::now();
        if (action == CancelInWrite || action == StopInWrite) CancelLocked();
        if (action == Factory || action == StopInWrite) service_stopped_ = true;
        if (action != Normal || local_reply_offset_ == local_reply_samples_) wrote_last_frame = true;
    }

    Action action;
    std::atomic<bool> wrote_last_frame{false};
    int writes = 0;
    bool service_stopped_ = false;
    bool audio_write_in_flight_ = false, local_write_in_flight_ = false;
    uint32_t local_reply_epoch_ = 0;
    size_t local_reply_samples_ = 0, local_reply_offset_ = 0;
    std::unique_ptr<int16_t[]> local_reply_;
    std::deque<std::unique_ptr<Task>> audio_playback_queue_;
    std::mutex audio_queue_mutex_;
    std::condition_variable audio_queue_cv_;
};

#define ESP_LOGW(tag, text) ((void)0)
#include "audio_output.inc"

int main() {
    TestPolicy();
    for (auto action : {AudioService::Normal, AudioService::CancelInWrite,
                        AudioService::StopInWrite, AudioService::Factory}) {
        pa_on = false;
        acquired = released = 0;
        AudioService audio(action);
        std::thread worker([&] { audio.AudioOutputTask(); });
        const auto budget = Clock::now() + 2s;
        while (Clock::now() < budget && (!audio.Completed() || audio.IsLocalPlaying())) {
            std::this_thread::sleep_for(1ms);
        }
        assert(audio.Completed() && !audio.IsLocalPlaying());
        audio.Stop();
        worker.join();
        assert(audio.WriteCount() == (action == AudioService::Normal ? 2 : 1));
        assert(!pa_on && acquired == released);
        assert(acquired == (action == AudioService::Factory ? 0 : 1));
        if (action == AudioService::Normal) assert(power_released - last_write >= 90ms);
    }
    std::puts("Local PCM powers speaker before first write, holds through DMA tail, releases on end/cancel/stop; factory unchanged");
}
