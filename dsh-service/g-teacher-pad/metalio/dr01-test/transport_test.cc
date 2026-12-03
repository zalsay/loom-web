#include "g_teacher_dr01.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "freertos/task.h"
#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace g_teacher_dr01;
std::string received, sent;
size_t consumed;
int connects, reads, writes, delays, disposals, entropy;
int cancel_mode;
bool stall_read, alloc_fail;
int64_t now, upload_pause, upload_started_at;
void* heap_caps_malloc(size_t n, uint32_t caps) {
    if (alloc_fail && (caps & MALLOC_CAP_SPIRAM)) return nullptr;
    return std::malloc(n);
}
void heap_caps_free(void* p) { std::free(p); }
int esp_crt_bundle_attach(void*) { return 0; }
void esp_fill_random(void* p, size_t n) { std::memset(p, ++entropy, n); }
int64_t esp_timer_get_time() { return now; }
void vTaskDelay(TickType_t ticks) { now += ticks * 10'000; ++delays; }
esp_tls_t* esp_tls_init() { return new esp_tls_t; }
int esp_tls_conn_destroy(esp_tls_t* tls) { ++disposals; delete tls; return 0; }
int esp_tls_conn_new_async(const char* host,int len,int port,const esp_tls_cfg_t* cfg,esp_tls_t*) {
    assert(std::string(host,len)=="pie.meetlife.com.cn" && port==443 && cfg->non_block);
    assert(cfg->crt_bundle_attach == esp_crt_bundle_attach && cfg->timeout_ms > 0);
    return ++connects == 1 ? 0 : 1;
}
ssize_t esp_tls_conn_write(esp_tls_t*, const void* p, size_t n) {
    if (++writes == 1) upload_started_at = now;
    if (now - upload_started_at < upload_pause || writes%5 == 0) return ESP_TLS_ERR_SSL_WANT_WRITE;
    n = std::min(n,size_t{193});
    sent.append(static_cast<const char*>(p),n);
    return n;
}
ssize_t esp_tls_conn_read(esp_tls_t*,void* p,size_t n) {
    if (++reads%5==0 || stall_read) return ESP_TLS_ERR_SSL_WANT_READ;
    n = std::min({n, size_t{17}, received.size()-consumed});
    std::memcpy(p,received.data()+consumed,n);
    consumed += n;
    return n;
}
bool cancelled(void*) { return cancel_mode == 1 || (cancel_mode == 2 && reads > 0) || (cancel_mode == 3 && writes > 0); }
std::string frame(const std::string& cont = {}, const std::string& audio = std::string("\xff\xd4\x01\x00",4)) {
    std::string f = "DR01";
    std::string model = R"({"status":"completed","output":[{"type":"message","role":"assistant","content":[{"type":"output_text","text":"这是回答。"}]}]})";
    std::string transcript = "测试";
    for (size_t n : {model.size(), transcript.size(), cont.size(), audio.size()}) {
        for (int i = 24; i >= 0; i -= 8) f += static_cast<char>(n >> i);
    }
    return f + model + transcript + cont + audio;
}
std::string response(const std::string& binary, std::string extra = {}) {
    return "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: " +
           std::to_string(binary.size()) + "\r\n" + extra + "\r\n" + binary;
}
void le(std::vector<uint8_t>& v, size_t off, unsigned val, size_t n) {
    while (n--) { v[off++] = val; val >>= 8; }
}
std::vector<uint8_t> wav(unsigned pcm) {
    std::vector<uint8_t> v(44+pcm);
    std::memcpy(v.data(), "RIFF", 4); le(v,4,v.size()-8,4); std::memcpy(v.data()+8,"WAVEfmt ",8);
    le(v,16,16,4); le(v,20,1,2); le(v,22,1,2); le(v,24,16000,4); le(v,28,32000,4); le(v,32,2,2); le(v,34,16,2);
    std::memcpy(v.data()+36,"data",4); le(v,40,pcm,4);
    for (size_t i=44;i<v.size();++i) v[i] = i*17;
    return v;
}
int main(int argc,char** argv) {
    assert(argc==2);
    auto sample = wav(3100);
    constexpr char kKey[] = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    Request request{kKey, sample.data(), sample.size(), cancelled, nullptr, "test_pad-17"};
    Response out;
    auto test = [&](std::string wire, Error expected, int mode = 0) {
        sent.clear(); received = wire; consumed = 0; connects = reads = writes = delays = disposals = 0; now = 0; cancel_mode = mode;
        assert(TranscribeAndReply(request,out) == expected);
        assert(connects <= 2 && disposals <= 1);
        if (expected != Error::kOk) assert(!out.audio() && out.audio_size()==0 && !*out.text() && out.text_size()==0 && !*out.reply());
    };
    auto valid = response(frame());
    test(valid, Error::kOk);
    assert(out.audio_size()==4 && out.audio()[0]==0xff && out.audio()[1]==0xd4 && out.audio()[2]==1 && out.audio()[3]==0);
    assert(reinterpret_cast<uintptr_t>(out.audio())%alignof(int16_t)==0);
    assert(std::string(out.text(),out.text_size())=="测试" && out.text()[out.text_size()]==0);
    assert(std::string(out.reply()) == "这是回答。");
    std::ofstream(std::string(argv[1])+"/request",std::ios::binary).write(sent.data(),sent.size());
    const auto uuid_one = sent.substr(sent.find("Idempotency-Key:"),53);
    test(valid, Error::kOk);
    assert(sent.substr(sent.find("Idempotency-Key:"),53)!=uuid_one);
    test(response(frame(std::string(64,'a'),{})), Error::kNeedsContinuation);
    test(valid + 'x', Error::kInvalidResponse);
    test(valid.substr(0,valid.size()-1), Error::kInvalidResponse);
    test(response(frame(),"Content-Encoding: identity\r\n"), Error::kInvalidResponse);
    test(response(frame(),"Content-Length: 12\r\n"), Error::kInvalidResponse);
    test(response(frame(),"Content-Type: application/octet-stream\r\n"), Error::kInvalidResponse);
    test(response(frame(),"Transfer-Encoding: chunked\r\n"), Error::kInvalidResponse);
    test("HTTP/1.1 200 OK\r\nX-Long: "+std::string(9000,'a')+"\r\n\r\n", Error::kInvalidResponse);
    test("HTTP/1.1 302 Found\r\nLocation: https://example.invalid/\r\n\r\n", Error::kInvalidResponse);
    test("HTTP/1.1 401 Unauthorized\r\n\r\n", Error::kUnauthorized);
    auto json_error = [](int status, const std::string& body) {
        return "HTTP/1.1 " + std::to_string(status) + " Error\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: " +
               std::to_string(body.size()) + "\r\n\r\n" + body;
    };
    test(json_error(403, R"({"error":"flashduck_device_not_bound"})"), Error::kDeviceNotBound);
    test(json_error(403, R"({"error":"voice_billing_denied"})"), Error::kBillingDenied);
    test(json_error(409, R"({"error":"voice_billing_denied"})"), Error::kBillingDenied);
    test(json_error(503, R"({"error":"flashduck_binding_unavailable"})"), Error::kBindingUnavailable);
    test(json_error(503, R"({"error":"voice_billing_unavailable"})"), Error::kServiceUnavailable);
    test(json_error(403, R"({"error":" flashduck_device_not_bound"})"), Error::kDenied);
    test(json_error(403, R"({"error":"flashduck_device_not_bound", "other":true})"), Error::kDenied);
    test(json_error(403, std::string(257, 'a')), Error::kDenied);
    test("HTTP/1.1 429 Too Many Requests\r\n\r\n", Error::kRateLimited);
    test(valid, Error::kCancelled,1); assert(sent.empty() && connects==0);
    test(valid, Error::kCancelled,2); assert(reads==1);
    test(valid, Error::kCancelled,3); assert(writes==1);
    upload_pause = 29'000'000;
    test(valid, Error::kOk);
    assert(!sent.empty() && reads > 0);
    upload_pause = 31'000'000;
    test(valid, Error::kTimeout);
    assert(now - upload_started_at == 30'000'000 && sent.empty() && reads == 0);
    upload_pause = 0;
    stall_read = true; test(valid, Error::kTimeout); stall_read = false;
    alloc_fail = true; test(valid, Error::kOutOfMemory); alloc_fail = false;
    request.device_key = "injected\r\nHost: bogus"; test(valid, Error::kInvalidRequest); assert(sent.empty());
    request.device_key = kKey;
    request.audio_model="invalid\"alias"; test(valid, Error::kInvalidRequest); assert(sent.empty());
    request.audio_model="test_pad";
    sample[24]=0; test(valid,Error::kInvalidRequest); assert(sent.empty());
    for (unsigned bytes : {3100, 3102, 3104, 256000}) {
        auto samples = wav(bytes);
        request.wav = samples.data(); request.wav_size = samples.size();
        // Simulate a fast TLS writer for the maximum upload while still exercising streaming.
        test(valid, Error::kOk);
        std::ofstream(std::string(argv[1])+"/request-"+std::to_string(bytes),std::ios::binary).write(sent.data(),sent.size());
        std::ofstream(std::string(argv[1])+"/wav-"+std::to_string(bytes),std::ios::binary).write(reinterpret_cast<const char*>(samples.data()),samples.size());
    }
}
