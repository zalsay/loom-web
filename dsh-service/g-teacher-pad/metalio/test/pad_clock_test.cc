#include <cassert>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cstdio>
#include <functional>
#include <vector>
#include <sys/time.h>

constexpr time_t kUtc = 1796227200; // 2026-12-02 16:00 UTC = 2026-12-03 00:00 Beijing.
using i2c_master_bus_handle_t = void*;
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGD(...) ((void)0)

time_t fake_now = kUtc;
time_t ClockTime(std::time_t*) { return fake_now; }

struct Pcf8563 {
    int saves = 0;
    bool ready = true;
    struct tm stored{};
    static Pcf8563& GetInstance() { static Pcf8563 rtc; return rtc; }
    bool Begin(i2c_master_bus_handle_t) { return ready; }
    bool IsReady() const { return ready; }
    bool SyncSystemToRtc() {
        ++saves;
        stored = *localtime(&fake_now);
        return true;
    }
    bool ApplyRtcToSystem() {
        const auto local = *localtime(&kUtc);
        return local.tm_year == 126 && local.tm_mon == 11 && local.tm_mday == 3 && local.tm_hour == 0;
    }
};

struct cJSON { int kind; double valuedouble; int valueint; };
cJSON sample{1, kUtc * 1000.0 + 250, 0};
cJSON offset{1, 480, 480};
cJSON section{2, 0, 0};
cJSON* cJSON_GetObjectItem(cJSON*, const char* name) {
    if (std::strcmp(name, "server_time") == 0) return &section;
    if (std::strcmp(name, "timestamp") == 0) return &sample;
    return &offset;
}
bool cJSON_IsNumber(cJSON* value) { return value && value->kind == 1; }
bool cJSON_IsObject(cJSON* value) { return value && value->kind == 2; }
struct timeval written{};
int WriteClock(const struct timeval* tv, void*) { written = *tv; return 0; }
#define settimeofday WriteClock
bool ApplyOtaTime(cJSON* root) {
    bool has_server_time_;
    #include "clock_ota.inc"
    return has_server_time_;
}
#undef settimeofday

using esp_event_base_t = int;
using IpHandler = void (*)(void*, esp_event_base_t, int32_t, void*);
using SyncHandler = void (*)(struct timeval*);
constexpr esp_event_base_t IP_EVENT = 1;
constexpr int IP_EVENT_STA_GOT_IP = 1, ESP_OK = 0;
IpHandler on_ip = nullptr;
SyncHandler on_sync = nullptr;
int init_calls = 0;
bool can_start = false;
struct esp_sntp_config_t { const char* server; bool wait_for_sync; SyncHandler sync_cb; };
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(server) {server, true, nullptr}
int esp_event_handler_register(esp_event_base_t base, int32_t event, IpHandler handler, void* arg) {
    assert(!on_ip && base == IP_EVENT && event == IP_EVENT_STA_GOT_IP && !arg);
    on_ip = handler;
    return ESP_OK;
}
int esp_netif_sntp_init(const esp_sntp_config_t* config) {
    assert(!config->wait_for_sync && config->sync_cb && config->server[0]);
    ++init_calls;
    if (!can_start) return -1;
    on_sync = config->sync_cb;
    return ESP_OK;
}
class Application {
public:
    static Application& GetInstance() { static Application app; return app; }
    void Schedule(std::function<void()> job) { tasks.emplace_back(job); }
    void Drain() {
        for (auto& job : tasks) job();
        tasks.clear();
    }
    std::vector<std::function<void()>> tasks;
};

#define time ClockTime
#include "clock_init.inc"
#undef time

int main() {
    setenv("TZ", "UTC0", 1);
    tzset();
    MetalioPeriph_InitPcf8563(nullptr);
    auto& rtc = Pcf8563::GetInstance();
    assert(rtc.ApplyRtcToSystem() && "Pad must convert midnight in Beijing, not UTC");
    assert(on_ip && !on_sync && init_calls == 0 && rtc.saves == 0);
    on_ip(nullptr, IP_EVENT, IP_EVENT_STA_GOT_IP, nullptr);
    assert(init_calls == 1 && !on_sync);
    can_start = true;
    on_ip(nullptr, IP_EVENT, IP_EVENT_STA_GOT_IP, nullptr);
    assert(init_calls == 2 && on_sync);
    on_ip(nullptr, IP_EVENT, IP_EVENT_STA_GOT_IP, nullptr);
    assert(init_calls == 2);
    auto& app = Application::GetInstance();
    fake_now = 0;
    on_sync(nullptr);
    assert(rtc.saves == 0 && app.tasks.size() == 1);
    app.Drain();
    assert(rtc.saves == 0);
    fake_now = kUtc;
    rtc.ready = false;
    on_sync(nullptr);
    app.Drain();
    assert(rtc.saves == 0);
    rtc.ready = true;
    on_sync(nullptr);
    assert(rtc.saves == 0 && app.tasks.size() == 1);
    app.Drain();
    assert(rtc.saves == 1 && rtc.stored.tm_mday == 3 && rtc.stored.tm_hour == 0);
    assert(mktime(&rtc.stored) == kUtc && "offline RTC restore must round-trip without another offset");
    cJSON root{};
    assert(ApplyOtaTime(&root));
    assert(written.tv_sec == kUtc && written.tv_usec == 250000 && "OTA epoch must not be shifted a second time");
    std::puts("Pad clock: Beijing midnight, RTC round-trip, one SNTP client, deferred write, and no double OTA offset passed");
}
