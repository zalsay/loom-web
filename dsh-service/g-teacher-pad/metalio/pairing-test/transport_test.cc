#include "g_teacher_pairing_wire.h"

#include "esp_crt_bundle.h"
#include "esp_tls.h"
#include "esp_timer.h"
#include "freertos/task.h"

#include <algorithm>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

using g_teacher_pairing_wire::Query;
using g_teacher_pairing_wire::Result;

namespace {

constexpr char kFakeKey[65] = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
constexpr auto kBound = "{\"data\":{\"state\":\"bound\"}}";
constexpr auto kUnbound = "{\"data\":{\"state\":\"unbound\"}}";
constexpr auto kPending = " {\n\"data\" : {\"expires_in\":180, \"code\":\"0042\", \"state\":\"pending\"}}\t\r\n";

struct State {
    std::string input;
    std::string output;
    size_t consumed = 0;
    size_t fragment = 512;
    int64_t clock = 0;
    int connects = 0;
    int opens = 0;
    int destroys = 0;
    int writes = 0;
    int reads = 0;
    bool slow_connect = false;
    bool fail_connect = false;
    bool write_error = false;
    bool first_want_io = false;
    bool never_ready = false;
    size_t cancel_after = static_cast<size_t>(-1);
    int64_t cancel_at = -1;
} s;

void Reset(std::string response) {
    s = State{};
    s.input = std::move(response);
}

std::string Http(std::string_view body, std::string_view header = "Content-Type: application/json\r\n") {
    return "HTTP/1.1 200 OK\r\n" + std::string(header) + "Content-Length: " + std::to_string(body.size()) +
        "\r\n\r\n" + std::string(body);
}

void ExactPost(bool start) {
    const std::string body = "{\"device_key\":\"" + std::string(kFakeKey) +
        (start ? "\",\"device_name\":\"织界Pad1\"}" : "\"}");
    assert(body.size() == (start ? 108 : 81));
    const std::string expected = std::string("POST /pi-api/api/devices/flashduck/pairing/") +
        (start ? "start" : "status") + " HTTP/1.1\r\nHost: pie.meetlife.com.cn\r\n"
        "Content-Type: application/json\r\nAccept: application/json\r\nAccept-Encoding: identity\r\nContent-Length: " +
        std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    assert(s.output == expected);
    assert(s.opens == 1 && s.destroys == 1);
}

void Expect(Result result, bool start = false) {
    const auto reply = Query(start, kFakeKey, nullptr, nullptr);
    assert(reply.result == result);
    assert(reply.code[0] == '\0' && reply.expires_in == 0);
}

bool Cancel(void* data) {
    assert(data == &s);
    return s.consumed >= s.cancel_after || (s.cancel_at >= 0 && s.clock >= s.cancel_at);
}

}  // namespace

int esp_crt_bundle_attach(void*) { return 0; }
int64_t esp_timer_get_time() { return s.clock; }
void vTaskDelay(TickType_t ticks) { s.clock += ticks * 10000; }

esp_tls_t* esp_tls_init() {
    ++s.opens;
    return new esp_tls_t{};
}

int esp_tls_conn_destroy(esp_tls_t* tls) {
    ++s.destroys;
    delete tls;
    return 0;
}

int esp_tls_conn_new_async(const char* host, int len, int port, const esp_tls_cfg_t* cfg, esp_tls_t*) {
    assert(std::string_view(host, len) == "pie.meetlife.com.cn");
    assert(port == 443 && cfg->non_block && cfg->timeout_ms == 3500);
    assert(cfg->crt_bundle_attach == esp_crt_bundle_attach);
    ++s.connects;
    if (s.fail_connect) return -1;
    return s.slow_connect && s.connects == 1 ? 0 : 1;
}

ssize_t esp_tls_conn_write(esp_tls_t*, const void* p, size_t n) {
    ++s.writes;
    if (s.write_error) return -1;
    if (s.first_want_io && s.writes == 1) return ESP_TLS_ERR_SSL_WANT_WRITE;
    const auto take = std::min(n, s.fragment);
    s.output.append(static_cast<const char*>(p), take);
    return take;
}

ssize_t esp_tls_conn_read(esp_tls_t*, void* p, size_t n) {
    ++s.reads;
    if (s.never_ready || (s.first_want_io && s.reads == 1)) return ESP_TLS_ERR_SSL_WANT_READ;
    const auto take = std::min({n, s.fragment, s.input.size() - s.consumed});
    std::memcpy(p, s.input.data() + s.consumed, take);
    s.consumed += take;
    return take;
}

// Host std::snprintf accepts %zu. Reject it at the boundary here so the
// focused test enforces the more limited formatter contract of the target.
int PairingTestNanoSnprintf(char* out, size_t len, const char* fmt, ...) {
    if (std::strstr(fmt, "%zu")) return -1;
    va_list args;
    va_start(args, fmt);
    const int result = std::vsnprintf(out, len, fmt, args);
    va_end(args);
    return result;
}

int main(int argc, char** argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--content-length-only")) {
        Reset(Http(kUnbound));
        const auto status = Query(false, kFakeKey, nullptr, nullptr);
        assert((status.result == Result::Unbound) && "Content-Length must use target-supported formatting");
        ExactPost(false);

        Reset(Http(kPending));
        s.fragment = 17;
        const auto start = Query(true, kFakeKey, nullptr, nullptr);
        assert(start.result == Result::Pending);
        ExactPost(true);
        std::puts("PASS: status remains 81 bytes; start sends UTF-8 织界Pad1 in a 108-byte request body");
        return 0;
    }
    assert(argc == 1);
    Reset(Http(kPending, "cOnTeNt-TyPe:\tApplication/JSON; charset=\"UTF-8\" \r\n"));
    s.fragment = 1;
    s.slow_connect = true;
    s.first_want_io = true;
    const auto pending = Query(true, kFakeKey, nullptr, nullptr);
    assert(pending.result == Result::Pending && pending.expires_in == 180);
    assert(std::string_view(pending.code) == "0042");
    assert(s.connects == 2);
    ExactPost(true);

    Reset(Http(kUnbound));
    Expect(Result::Unbound);
    ExactPost(false);
    Reset(Http(kBound));
    Expect(Result::Bound);
    ExactPost(false);
    Reset(Http(std::string(kBound) + std::string(256 - std::strlen(kBound), ' ')));
    Expect(Result::Bound);

    Reset("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nTransfer-Encoding: chunked\r\n\r\n"
          "8\r\n{\"data\":\r\n12\r\n{\"state\":\"bound\"}}\r\n0\r\n\r\n");
    s.fragment = 2;
    Expect(Result::Bound);

    for (const auto result : {Result::Restricted, Result::RateLimited, Result::Unsupported, Result::Unavailable}) {
        const char* status = result == Result::Restricted ? "403 Forbidden" : result == Result::RateLimited ?
            "429 Too Many Requests" : result == Result::Unsupported ? "404 Not Found" : "503 Unavailable";
        Reset(std::string("HTTP/1.1 ") + status + "\r\n" + std::string(2000, 'e'));
        s.fragment = 1;
        Expect(result);
        assert(s.consumed == std::strlen(status) + std::strlen("HTTP/1.1 \r\n"));
        ExactPost(false);
    }

    Reset("HTTP/1.1 307 Temporary Redirect\r\nLocation: https://elsewhere.invalid/\r\n\r\n");
    Expect(Result::Unavailable, true);
    ExactPost(true);
    assert(s.connects == 1);

    const char* invalid_json[] = {
        "", "null", "[]", "{\"data\":{\"state\":\"bound\"},\"extra\":0}",
        "{\"data\":{\"state\":\"bound\",\"state\":\"unbound\"}}", "{\"data\":{\"state\":\"Bound\"}}",
        "{\"data\":{\"state\":\"\\u0062ound\"}}", "{\"data\":{\"state\":\"unbound\",\"code\":\"0042\"}}",
        "{\"data\":{\"state\":\"pending\"}}", "{\"data\":{\"state\":\"pending\",\"code\":42,\"expires_in\":2}}",
        "{\"data\":{\"state\":\"pending\",\"code\":\"042\",\"expires_in\":2}}",
        "{\"data\":{\"state\":\"pending\",\"code\":\"００４２\",\"expires_in\":2}}",
        "{\"data\":{\"state\":\"pending\",\"code\":\"0042\",\"code\":\"0043\",\"expires_in\":2}}",
        "{\"data\":{\"state\":\"pending\",\"code\":\"0042\",\"expires_in\":0}}",
        "{\"data\":{\"state\":\"pending\",\"code\":\"0042\",\"expires_in\":02}}",
        "{\"data\":{\"state\":\"pending\",\"code\":\"0042\",\"expires_in\":2.0}}",
        "{\"data\":{\"state\":\"pending\",\"code\":\"0042\",\"expires_in\":1e2}}",
        "{\"data\":{\"state\":\"pending\",\"code\":\"0042\",\"expires_in\":181}}",
        "{\"data\":{\"state\":\"pending\",\"code\":\"0042\",\"expires_in\":999999999}}",
        "{\"data\":{\"state\":\"bound\"}}{}", "{\"data\":{\"state\":\"bound\",}}",
    };
    for (const char* invalid : invalid_json) {
        Reset(Http(invalid));
        Expect(Result::Unavailable);
    }
    Reset(Http(std::string(kBound) + '\0'));
    Expect(Result::Unavailable);

    for (const char* headers : {"", "Content-Type: text/html\r\n", "Content-Type: application/json; charset=ascii\r\n",
        "Content-Type: application/json\r\nContent-Encoding: gzip\r\n",
        "Content-Type: application/json\r\nContent-Type: application/json\r\n",
        "Content-Type: application/json\r\nContent-Length: 26\r\n",
        "Content-Type: application/json\r\nTransfer-Encoding: chunked\r\n",
        "Content-Type : application/json\r\n"}) {
        Reset(Http(kBound, headers));
        Expect(Result::Unavailable);
    }
    Reset(Http(kBound, "Content-Type: application/json\r\nX-Big: " + std::string(2000, 'x') + "\r\n"));
    Expect(Result::Unavailable);
    std::string long_headers = "Content-Type: application/json\r\n";
    for (int i = 0; i < 8; ++i) long_headers += "X-Pad: " + std::string(600, 'x') + "\r\n";
    Reset(Http(kBound, long_headers));
    Expect(Result::Unavailable);
    Reset(Http(std::string(257, ' ')));
    Expect(Result::Unavailable);
    Reset(Http(kBound) + "extra");
    Expect(Result::Unavailable);
    Reset(Http(kBound));
    s.input.pop_back();
    Expect(Result::Unavailable);
    for (const char* invalid : {"101\r\n", "1;extra\r\nx\r\n0\r\n\r\n", "0\r\nX: a\r\n\r\n", "8\r\n{\"data\":\n"}) {
        Reset(std::string("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nTransfer-Encoding: chunked\r\n\r\n") + invalid);
        Expect(Result::Unavailable);
    }

    Reset(Http(kBound));
    char bad[65];
    std::memcpy(bad, kFakeKey, sizeof(bad));
    bad[0] = 'A';
    assert(Query(false, bad, nullptr, nullptr).result == Result::Unavailable);
    bad[0] = 'a';
    bad[64] = 'a';
    assert(Query(false, bad, nullptr, nullptr).result == Result::Unavailable);
    assert(s.opens == 0 && s.output.empty());

    Reset(Http(kBound));
    s.cancel_at = 0;
    assert(Query(true, kFakeKey, Cancel, &s).result == Result::Cancelled && s.opens == 0);
    Reset(Http(kBound));
    s.cancel_after = 1;
    s.fragment = 1;
    assert(Query(true, kFakeKey, Cancel, &s).result == Result::Cancelled);
    ExactPost(true);
    Reset(Http(kBound));
    s.cancel_at = 20000;
    s.never_ready = true;
    assert(Query(true, kFakeKey, Cancel, &s).result == Result::Cancelled && s.clock == 20000);
    Reset(Http(kBound));
    s.never_ready = true;
    Expect(Result::Offline);
    assert(s.connects == 1 && s.clock == 8000000);
    Reset(Http(kBound));
    s.fail_connect = true;
    Expect(Result::Offline);
    assert(s.connects == 1 && s.destroys == 1 && s.writes == 0);
    Reset(Http(kBound));
    s.write_error = true;
    Expect(Result::Offline);
    assert(s.writes == 1 && s.output.empty());

    std::puts("Pad pairing: fixed HTTPS endpoints, exact payload, bounded HTTP/JSON, error mapping, cancellation and no retries passed");
}
