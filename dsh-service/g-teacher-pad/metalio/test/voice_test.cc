#include "g_teacher_voice.h"
#include "g_teacher_history.h"

#include "application.h"
#include "board.h"
#include "boot_key_handler.h"
#include "g_teacher_dr01.h"
#include <esp_heap_caps.h>
#include <freertos/task.h>
#include "g_teacher_pairing.h"

#include <array>
#include <cassert>
#include <cstring>
#include <deque>
#include <iostream>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using GTeacherVoice::Status;
namespace Voice = GTeacherVoice;
using Result = AudioService::LocalPcmResult;
namespace Dr = g_teacher_dr01;

constexpr char kKey[] = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
constexpr char kAlias[] = "pad";
constexpr char kTranscript[] = "纸桥";
constexpr char kReplyText[] = "试试把纸折起来。";
constexpr std::array<uint8_t, 6> kReply{0x34, 0x12, 0x00, 0x00, 0xff, 0xff};
constexpr size_t kMax = 128000;

enum class Context { Display, App, Worker };
struct Fake {
    Context context = Context::Display;
    uint32_t held = 0;
    bool bound = true;
    bool online = true;
    bool boot_ready = true;
    bool factory_voice = false;
    DeviceState device_state = kDeviceStateIdle;
    bool allow_worker = true;
    bool allow_wav = true;
    bool sd_available = false;
    bool capturing = false;
    bool playing = false;
    size_t samples = 0;
    AudioService::LocalIsHeld check_held = nullptr;
    void* capture_context = nullptr;
    int ensure_calls = 0, begin_calls = 0, stop_calls = 0, take_calls = 0;
    int cancel_calls = 0, play_calls = 0, key_loads = 0;
    int requests = 0, tasks_deleted = 0, wav_allocations = 0, save_calls = 0;
    Dr::Error result = Dr::Error::kOk;
    std::function<void()> during_request;
    std::deque<std::function<void()>> app;
    std::deque<std::pair<TaskFunction_t, void*>> worker;
    std::vector<uint8_t> wav;
} f;

int16_t Sample(size_t i) { return static_cast<int16_t>(static_cast<int>(i % 2001) - 1000); }

void Check(Status status, const char* text = "", const char* reply = nullptr) {
    const auto s = Voice::Read();
    assert(s.status == status);
    assert(!std::strcmp(s.transcript, text));
    if (reply) assert(!std::strcmp(s.reply, reply));
}

void Reset() {
    f.held = 0;
    Voice::Cancel();
    assert(f.app.empty() && f.worker.empty() && f.wav_allocations == 0);
    f = {};
    Check(Status::Idle);
}

void RunApp() {
    assert(f.context == Context::Display && f.app.size() == 1);
    auto fn = std::move(f.app.front());
    f.app.pop_front();
    f.context = Context::App;
    fn();
    f.context = Context::Display;
}

void RunWorker() {
    assert(f.context == Context::Display && f.worker.size() == 1);
    const auto [fn, arg] = f.worker.front();
    f.worker.pop_front();
    f.context = Context::Worker;
    const auto deleted = f.tasks_deleted;
    fn(arg);
    assert(f.tasks_deleted == deleted + 1);
    f.context = Context::Display;
}

void Press() {
    static uint32_t next_hold = 0;
    f.held = ++next_hold;
}

void Begin() {
    Press();
    auto rev = Voice::Read().revision;
    Voice::Begin(f.held);
    Check(Status::Starting);
    assert(Voice::Read().revision == rev + 1 && f.app.size() == 1);
}

void Start() {
    Begin();
    RunApp();
    Check(Status::Recording);
    assert(f.capturing && f.check_held(f.capture_context));
    assert(f.worker.empty() && f.requests == 0);
}

void Release() {
    f.held = 0;
    if (f.check_held) assert(!f.check_held(f.capture_context));
    Voice::Poll();
}

void NoSubmission() { assert(f.worker.empty() && f.requests == 0 && f.play_calls == 0); }

uint32_t Little(size_t offset, size_t bytes) {
    uint32_t n = 0;
    for (size_t i = 0; i < bytes; ++i) n |= uint32_t(f.wav.at(offset + i)) << (8 * i);
    return n;
}

void CheckWav(size_t samples) {
    assert(f.wav.size() == 44 + samples * 2);
    assert(f.wav.size() <= Dr::kMaxWavBytes);
    assert(!std::memcmp(f.wav.data(), "RIFF", 4));
    assert(!std::memcmp(f.wav.data() + 8, "WAVEfmt ", 8));
    assert(!std::memcmp(f.wav.data() + 36, "data", 4));
    assert(Little(4, 4) == f.wav.size() - 8);
    assert(Little(16, 4) == 16 && Little(20, 2) == 1 && Little(22, 2) == 1);
    assert(Little(24, 4) == 16000 && Little(28, 4) == 32000);
    assert(Little(32, 2) == 2 && Little(34, 2) == 16);
    assert(Little(40, 4) == samples * 2);
    for (size_t i = 0; i < samples; ++i) assert(Little(44 + i * 2, 2) == static_cast<uint16_t>(Sample(i)));
}

void QueueFinish() {
    RunWorker();
    Check(Status::Sending);
    assert(f.app.empty() && f.play_calls == 0);
    Voice::Poll();
    Voice::Poll();
    assert(f.app.size() == 1 && f.play_calls == 0);
}

void Normal() {
    f.sd_available = true;
    Start();
    Voice::Begin(f.held);  // Repeated long-press callback is not a second capture.
    f.samples = 1600;      // Exactly the 100 ms minimum.
    for (int i = 0; i < 3; ++i) Voice::Poll();
    Check(Status::Recording);
    NoSubmission();
    Release();
    Check(Status::Sending);
    Voice::Poll();
    assert(f.worker.size() == 1 && f.requests == 0 && f.stop_calls == 1 && f.take_calls == 1);
    QueueFinish();
    assert(f.requests == 1 && f.begin_calls == 1);
    CheckWav(1600);
    RunApp();
    Check(Status::Playing, kTranscript, kReplyText);
    assert(f.playing && f.play_calls == 1 && f.save_calls == 1 && Voice::Read().saved);
    Voice::Poll();
    Check(Status::Playing, kTranscript);
    f.playing = false;  // Simulate codec draining naturally.
    Voice::Poll();
    Check(Status::Done, kTranscript, kReplyText);
    assert(f.cancel_calls == 0);
}

void ReleasedBeforeApp() {
    for (bool poll_before_app : {false, true}) {
        Reset();
        Begin();
        f.held = 0;
        if (poll_before_app) Voice::Poll();
        RunApp();
        Check(Status::TooShort);
        assert(f.key_loads == 0 && f.ensure_calls == 0 && f.begin_calls == 0);
        NoSubmission();
    }
}

void StaleHold() {
    Voice::Begin(0);
    f.held = 100000;
    Voice::Begin(f.held - 1);
    Check(Status::Idle);
    assert(f.app.empty());
    Begin();
    const auto old_hold = f.held;
    Press();  // A new physical press appeared before the old callback executes.
    RunApp();
    Check(Status::TooShort);
    Voice::Begin(old_hold);
    assert(f.app.empty() && f.begin_calls == 0);
    NoSubmission();
}

void ShortAndOversizedCapture() {
    for (auto samples : {size_t(0), size_t(1599), kMax + 1}) {
        Reset();
        Start();
        f.samples = samples;
        Release();
        Check(Status::TooShort);
        assert(f.stop_calls == 1 && f.take_calls == 1);
        NoSubmission();
    }
}

void CaptureLimit() {
    Start();
    f.samples = kMax;
    f.capturing = false;  // Fake input task hit its hard cap, button still held.
    Voice::Poll();
    Check(Status::Limit);
    Voice::Begin(f.held);
    for (int i = 0; i < 3; ++i) Voice::Poll();
    Check(Status::Limit);
    assert(f.stop_calls == 0 && f.take_calls == 0);
    NoSubmission();
    Release();
    Check(Status::Sending);
    QueueFinish();
    assert(f.requests == 1);
    CheckWav(kMax);
    RunApp();
    Check(Status::Playing, kTranscript);
}

void CancelRecording() {
    Start();
    f.samples = 8192;
    Voice::Cancel();
    Check(Status::Idle);
    assert(f.cancel_calls == 1 && !f.capturing && f.samples == 0);
    Voice::Begin(f.held);  // Cannot restart on the cancelled physical hold.
    Release();
    assert(f.app.empty() && f.take_calls == 0);
    NoSubmission();
}

void CancelNotYetStarted() {
    Press(); // Physical press exists, but its LVGL callback is still queued.
    Voice::Cancel();
    Voice::Begin(f.held);
    Check(Status::Idle);
    assert(f.app.empty());
    NoSubmission();

    Begin(); // Fresh hold, queued on application now.
    Voice::Cancel();
    RunApp();
    Check(Status::Idle);
    assert(f.key_loads == 0 && f.begin_calls == 0);
    NoSubmission();
}

void CancelWorkerQueued() {
    Start();
    f.samples = 4096;
    Release();
    assert(f.worker.size() == 1);
    Voice::Cancel();
    RunWorker();
    Voice::Poll();
    Check(Status::Idle);
    assert(f.app.empty());
    NoSubmission();
}

void CancelLateResult() {
    Start();
    f.samples = 4096;
    Release();
    f.during_request = [] {
        Voice::Cancel();
        Check(Status::Idle);
        Press();
        Voice::Begin(f.held);
        Check(Status::Busy);  // No second worker while the old request is unwinding.
        assert(f.app.empty() && f.worker.empty());
    };
    RunWorker();  // Transport explicitly yields to Cancel, then returns success anyway.
    Voice::Poll();
    Check(Status::Busy);
    assert(f.requests == 1 && f.app.empty() && f.play_calls == 0 && !f.playing && f.save_calls == 0);
    f.during_request = {};
    Begin();
    RunApp();
    Check(Status::Recording); // Old worker no longer blocks a new press.
}

void CancelFinishQueued() {
    Start();
    f.samples = 4096;
    Release();
    QueueFinish();
    Voice::Cancel();
    RunApp();
    Check(Status::Idle);
    assert(f.requests == 1 && f.play_calls == 0 && !f.playing);
}

void StopPlayback() {
    Start();
    f.samples = 4096;
    Release();
    QueueFinish();
    RunApp();
    Check(Status::Playing, kTranscript);
    Voice::Cancel();
    Voice::Poll();
    Check(Status::Idle);
    assert(f.play_calls == 1 && f.cancel_calls == 1 && !f.playing);
}

void Unbound() {
    f.bound = false;
    Begin();
    RunApp();
    Check(Status::NotBound);
    assert(f.key_loads == 1 && f.ensure_calls == 0 && f.begin_calls == 0);
    NoSubmission();
}

void BillingAndNetwork() {
    for (const auto& [error, status] : {
        std::pair{Dr::Error::kDeviceNotBound, Status::NotBound},
        std::pair{Dr::Error::kBindingUnavailable, Status::BindingUnavailable},
        std::pair{Dr::Error::kUnauthorized, Status::BindingUnavailable},
        std::pair{Dr::Error::kBillingDenied, Status::QuotaLimited},
        std::pair{Dr::Error::kRateLimited, Status::QuotaLimited},
    }) {
        Reset();
        Start();
        f.samples = 4096;
        f.result = error;
        Release();
        QueueFinish();
        RunApp();
        Check(status);
        assert(f.requests == 1 && !f.play_calls);
        assert(f.bound == (error != Dr::Error::kDeviceNotBound));
    }
    Reset();
    f.online = false;
    Begin();
    RunApp();
    Check(Status::Offline);
    NoSubmission();
    Reset();
    Start();
    f.samples = 4096;
    Release();
    f.bound = false;
    QueueFinish();
    RunApp();
    Check(Status::NotBound);
    assert(!f.requests && !f.play_calls);
}

void FactoryBusy() {
    for (int blocker = 0; blocker < 3; ++blocker) {
        Reset();
        Begin();
        // Set the blocker after display admission; the real application task must recheck.
        if (blocker == 0) f.boot_ready = false;
        if (blocker == 1) f.factory_voice = true;
        if (blocker == 2) f.device_state = kDeviceStateListening;
        RunApp();
        Check(Status::Unavailable);
        assert(f.key_loads == 0 && f.ensure_calls == 0 && f.begin_calls == 0);
        NoSubmission();
    }
    Reset();
    Start();
    f.samples = 4096;
    Release();
    QueueFinish();
    f.device_state = kDeviceStateSpeaking;
    RunApp();
    Check(Status::Unavailable);
    assert(f.requests == 1 && f.play_calls == 0);
}

void OfflineFailures() {
    Start();
    f.samples = 4096;
    f.allow_worker = false;
    Release();
    Check(Status::Unavailable);
    NoSubmission();
    Reset();
    Start();
    f.samples = 4096;
    Release();
    f.allow_wav = false;
    QueueFinish();
    RunApp();
    Check(Status::Failed);
    NoSubmission();
    Reset();
    Start();
    f.samples = 4096;
    Release();
    f.result = Dr::Error::kNeedsContinuation;
    QueueFinish();
    RunApp();
    Check(Status::Unsupported);
    assert(f.requests == 1 && f.play_calls == 0);
}
}  // namespace

uint32_t BootKey_GetHoldId() { return f.held; }

Application& Application::GetInstance() { static Application app; return app; }
AudioService& Application::GetAudioService() { static AudioService audio; return audio; }
bool Application::IsBootReady() const { return f.boot_ready; }
bool Application::IsXiaozhiVoiceActive() const { return f.factory_voice; }
DeviceState Application::GetDeviceState() const { return f.device_state; }
void Application::EnsureAudioServiceRunning() {
    assert(f.context == Context::App);
    ++f.ensure_calls;
}
void Application::Schedule(std::function<void()> fn) {
    assert(f.context != Context::App);
    f.app.push_back(std::move(fn));
}

Result AudioService::BeginLocalCapture(LocalIsHeld held, void* context) {
    assert(f.context == Context::App && !f.capturing && !f.playing);
    assert(held && held(context));
    ++f.begin_calls;
    f.check_held = held;
    f.capture_context = context;
    f.capturing = true;
    return Result::Ok;
}
void AudioService::StopLocalCapture() { ++f.stop_calls; f.capturing = false; }
bool AudioService::IsLocalCapturing() { return f.capturing; }
Result AudioService::TakeLocalCapture(LocalCapture& capture) {
    assert(!f.capturing && f.context == Context::Display);
    ++f.take_calls;
    capture.samples = std::exchange(f.samples, 0);
    if (!capture.samples) return Result::Empty;
    capture.pcm.reset(static_cast<int16_t*>(std::malloc(capture.samples * sizeof(int16_t))));
    assert(capture.pcm);
    for (size_t i = 0; i < capture.samples; ++i) capture.pcm[i] = Sample(i);
    return Result::Ok;
}
Result AudioService::PlayLocalPcm(const uint8_t* pcm, size_t bytes) {
    assert(f.context == Context::App && !f.capturing && !f.playing);
    assert(bytes == kReply.size() && !std::memcmp(pcm, kReply.data(), bytes));
    ++f.play_calls;
    f.playing = true;
    return Result::Ok;
}
bool AudioService::IsLocalPlaying() { return f.playing; }
void AudioService::CancelLocalPcm() {
    ++f.cancel_calls;
    f.capturing = f.playing = false;
    f.samples = 0;
}

Board& Board::GetInstance() { static Board board; return board; }
bool Board::IsNetworkReady() { return f.online; }

namespace GTeacherPairing {
bool LoadBoundKey(char (&hex)[65]) {
    assert(f.context != Context::Display);
    ++f.key_loads;
    if (f.bound) std::memcpy(hex, kKey, sizeof(hex));
    return f.bound;
}
void Invalidate() { assert(f.context == Context::Worker); f.bound = false; }
}

BaseType_t xTaskCreate(TaskFunction_t fn, const char* name, uint32_t stack, void* arg,
                       unsigned priority, TaskHandle_t* handle) {
    assert(f.context == Context::Display && f.worker.empty());
    assert(std::string_view(name) == "gteacher_dr01" && stack > 0 && priority > 0 && !handle);
    if (!f.allow_worker) return 0;
    f.worker.emplace_back(fn, arg);
    return pdPASS;
}
void vTaskDelete(TaskHandle_t task) { assert(f.context == Context::Worker && !task); ++f.tasks_deleted; }

void* heap_caps_malloc(size_t bytes, unsigned caps) {
    assert(f.context == Context::Worker && caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!f.allow_wav) return nullptr;
    ++f.wav_allocations;
    return std::malloc(bytes);
}
void heap_caps_free(void* p) { assert(p && f.wav_allocations == 1); --f.wav_allocations; std::free(p); }

namespace g_teacher_dr01 {
Response::~Response() { Reset(); }
void Response::Reset() {
    delete[] audio_;
    audio_ = nullptr;
    audio_size_ = transcript_size_ = 0;
    transcript_[0] = '\0';
}
Error TranscribeAndReply(const Request& request, Response& out) {
    assert(f.context == Context::Worker && f.held == 0 && !f.capturing);
    assert(!std::strcmp(request.device_key, kKey) && !std::strcmp(request.audio_model, kAlias));
    assert(request.is_cancelled && !request.is_cancelled(request.cancel_context));
    ++f.requests;
    f.wav.assign(request.wav, request.wav + request.wav_size);
    if (f.during_request) {
        // Explicit scheduling point: no real threads, locks, timers or transport delays.
        f.context = Context::Display;
        f.during_request();
        f.context = Context::Worker;
        assert(request.is_cancelled(request.cancel_context));
    }
    if (f.result != Error::kOk) return f.result;
    out.audio_ = new uint8_t[kReply.size()];
    std::memcpy(out.audio_, kReply.data(), kReply.size());
    out.audio_size_ = kReply.size();
    std::memcpy(out.transcript_, kTranscript, sizeof(kTranscript));
    out.transcript_size_ = sizeof(kTranscript) - 1;
    std::memcpy(out.reply_, kReplyText, sizeof(kReplyText));
    return Error::kOk;
}
}  // namespace g_teacher_dr01

int main() {
    const std::pair<const char*, void (*)()> cases[] = {
        {"press / release, PCM WAV, playback completion", Normal},
        {"release before application task (with and without display poll)", ReleasedBeforeApp},
        {"zero, superseded and stale hold IDs", StaleHold},
        {"empty, short and oversized capture", ShortAndOversizedCapture},
        {"8 s limit waits for release and submits exactly 128,000 samples", CaptureLimit},
        {"cancel during recording and reject duplicate hold", CancelRecording},
        {"cancel before display or application starts capture", CancelNotYetStarted},
        {"cancel before worker starts", CancelWorkerQueued},
        {"cancel during request, suppress late success, worker busy and recovery", CancelLateResult},
        {"cancel after result but before application finish", CancelFinishQueued},
        {"cancel stops active playback and clears transcript", StopPlayback},
        {"unbound Pad prevents capture", Unbound},
        {"revocation, billing rejection and offline states do not replay or play", BillingAndNetwork},
        {"factory boot readiness, voice and device state guard recording/playback", FactoryBusy},
        {"worker launch failure, WAV allocation failure and unsupported continuation", OfflineFailures},
    };
    for (const auto& [name, test] : cases) {
        Reset();
        test();
        std::cout << "PASS: " << name << std::endl;
    }
    Reset();
    std::cout << "OK: " << std::size(cases) << " offline production voice controller cases\n";
}

bool GTeacherHistory::Append(const char* transcript, const char* reply) {
    assert(f.context == Context::Worker && !f.playing);
    assert(std::strcmp(transcript, kTranscript) == 0 && std::strcmp(reply, kReplyText) == 0);
    ++f.save_calls;
    return f.sd_available;
}
