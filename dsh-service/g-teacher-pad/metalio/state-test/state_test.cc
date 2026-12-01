#include "g_teacher_pairing.h"
#include "g_teacher_pairing_wire.h"
#include "board.h"
#include <freertos/task.h>
#include <nvs_flash.h>
#include <array>
#include <cassert>
#include <cstring>
#include <functional>
#include <iostream>
#include <string_view>

#include "checklist_cache.h"

void checklist_cache_clear() {} // UI cache is outside this state-machine fixture.

namespace P = GTeacherPairing;
namespace W = g_teacher_pairing_wire;
using S = P::Status;
namespace {
constexpr int64_t sec = 1000000;
constexpr char key[] = "abababababababababababababababababababababababababababababababab";
std::array<uint8_t, 34> stored, staged;
bool exists, fail_write, network = true;
int64_t now = 1;
unsigned rng, requests, writes, waits;
TaskFunction_t work;
std::function<W::Reply(bool, W::Cancelled, void*)> mock;
std::function<void()> on_wait;
void Check(S status, std::string_view code = {}) {
    auto snapshot = P::Read();
    assert(snapshot.status == status && snapshot.code == code);
    assert((snapshot.remaining_seconds > 0) == (status == S::Pending));
}
void Gate(bool enabled) {
    char out[65];
    assert(P::LoadBoundKey(out) == enabled);
    assert(std::string_view(out) == (enabled ? key : ""));
}
void Run() {
    assert(work);
    work(nullptr);
    assert(!work);
}
}
Board& Board::GetInstance() { static Board board; return board; }
bool Board::IsNetworkReady() { return network; }
int64_t esp_timer_get_time() { return now; }
void esp_fill_random(void* p, size_t n) { assert(network && n == 32); ++rng; std::memset(p, 0xab, n); }
int nvs_flash_init_partition(const char* p) { assert(std::string_view(p) == "gteacher_cfg"); return ESP_OK; }
int nvs_open_from_partition(const char* p, const char* ns, int mode, nvs_handle_t* h) {
    assert(std::string_view(p) == "gteacher_cfg" && std::string_view(ns) == "gt_binding");
    *h = mode + 1;
    return mode == NVS_READONLY && !exists ? ESP_ERR_NVS_NOT_FOUND : ESP_OK;
}
int nvs_get_blob(nvs_handle_t h, const char* k, void* out, size_t* len) {
    assert(h == 1 && exists && std::string_view(k) == "identity_v1" && *len == stored.size());
    std::memcpy(out, stored.data(), stored.size()); return ESP_OK;
}
int nvs_set_blob(nvs_handle_t h, const char* k, const void* p, size_t n) {
    assert(h == 2 && std::string_view(k) == "identity_v1" && n == stored.size());
    std::memcpy(staged.data(), p, n); return ESP_OK;
}
int nvs_commit(nvs_handle_t h) {
    assert(h == 2);
    if (fail_write) return ESP_FAIL;
    ++writes; exists = true; stored = staged; return ESP_OK;
}
void nvs_close(nvs_handle_t) {}
int xTaskCreate(TaskFunction_t fn, const char*, uint32_t, void*, unsigned, TaskHandle_t* h) {
    assert(!work); work = fn; *h = &work; return 1;
}
void xTaskNotifyGive(TaskHandle_t h) { assert(h == &work); }
uint32_t ulTaskNotifyTake(bool, unsigned) { assert(++waits < 25); on_wait(); return 1; }
void vTaskDelete(TaskHandle_t h) { assert(!h); work = nullptr; }
W::Reply W::Query(bool start, const char (&hex)[65], W::Cancelled cancelled, void* context) {
    assert(network && exists && std::string_view(hex) == key && !cancelled(context));
    ++requests; return mock(start, cancelled, context);
}

int main(int argc, char** argv) {
    if (argc == 2) {
        exists = true; stored.fill(0xab); stored[1] = 1;
        const bool corrupt = std::string_view(argv[1]) == "corrupt";
        stored[0] = corrupt ? 99 : 1;
        Gate(!corrupt);
        P::Open();
        on_wait = [&] { Check(corrupt ? S::IdentityError : S::Bound); P::Close(); };
        mock = [&](bool start, auto, void*) { assert(!start && !corrupt); return W::Reply{W::Result::Bound, {}, 0}; };
        now++; Run();
        assert(!writes && !rng);
        return 0;
    }
    Gate(false);
    network = false;
    P::Open(); now++;
    on_wait = [&] { Check(S::Offline); P::Close(); }; Run();
    network = true;
    P::Open(); now++;
    on_wait = [&] { Check(S::Unbound); P::Close(); }; Run();
    assert(!rng && !writes && !requests);

    P::Open(); P::Start(); now++;
    mock = [&](bool start, auto, void*) {
        if (requests == 1) { assert(start); return W::Reply{W::Result::Pending, "0042", 180}; }
        if (requests == 2) { assert(!start); return W::Reply{W::Result::Unbound, {}, 0}; }
        if (requests == 3) { assert(start); return W::Reply{W::Result::Pending, "0099", 180}; }
        assert(requests == 4 && !start);
        return W::Reply{W::Result::Bound, {}, 0};
    };
    on_wait = [&] {
        if (requests == 1) {
            Check(S::Pending, "0042"); Gate(false);
            now += 181 * sec;
            Check(S::Checking);
        } else if (requests == 2) {
            Check(S::Checking); ++now;
        } else if (requests == 3) {
            Check(S::Pending, "0099"); now += 6 * sec;
        } else {
            Check(S::Bound); Gate(true); P::Close(); Check(S::Idle);
        }
    };
    Run(); assert(rng == 1 && writes == 2);

    // Closing or switching views while HTTPS is in flight must drop the reply.
    P::Open(); now++;
    mock = [&](bool start, auto cancelled, void* turn) {
        assert(!start); P::Close(); assert(cancelled(turn));
        return W::Reply{W::Result::Unbound, {}, 0};
    };
    Run(); Gate(true); Check(S::Idle);
    P::Invalidate(); Gate(false); assert(writes == 3 && !stored[1] && rng == 1);

    P::Open(); P::Start(); now++;
    unsigned limited = requests + 1;
    mock = [&](bool start, auto, void*) {
        assert(start);
        if (requests == limited) return W::Reply{W::Result::RateLimited, {}, 0};
        return W::Reply{W::Result::Restricted, {}, 0};
    };
    unsigned visits = 0;
    on_wait = [&] {
        if (visits++ == 0) {
            Check(S::RateLimited); P::Start(); now += 59 * sec;
        } else if (visits == 2) {
            Check(S::RateLimited); assert(requests == limited); now += sec;
        } else {
            assert(requests == limited + 1); Check(S::Restricted); P::Close();
        }
    };
    Run(); Gate(false);

    // A failed recording-gate write cannot send a model request or replace the identity.
    fail_write = true; P::Open(); now++;
    mock = [](bool start, auto, void*) { assert(!start); return W::Reply{W::Result::Bound, {}, 0}; };
    on_wait = [&] { Check(S::IdentityError); Gate(false); P::Close(); };
    Run(); assert(writes == 3 && rng == 1);
    std::cout << "PASS: pairing visibility/expiry, persistence, revocation, cancellation, cooldown, and NVS failures\n";
}
