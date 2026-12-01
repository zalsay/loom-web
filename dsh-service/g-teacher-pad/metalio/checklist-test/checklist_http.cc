#include "task_checklist_http.h"
#include <cassert>
#include <map>
#include <string>
#include <iostream>

namespace {
esp_http_client_config_t cfg{};
std::map<std::string, std::string> headers;
std::string payload;
int status, post_length, opens, closes;
bool complete;
}
void* esp_http_client_init(const esp_http_client_config_t* c) {
    cfg = *c;
    ++opens;
    return &cfg;
}
int esp_http_client_set_header(void*, const char* key, const char* value) { headers[key] = value; return 0; }
int esp_http_client_set_post_field(void*, const char*, int len) { post_length = len; return 0; }
int esp_http_client_perform(void*) {
    esp_http_client_event_t e{HTTP_EVENT_ON_DATA, cfg.user_data, payload.data(), static_cast<int>(payload.size())};
    cfg.event_handler(&e);  // Exercise the cap even if event return is ignored.
    return ESP_OK;
}
bool esp_http_client_is_complete_data_received(void*) { return complete; }
int esp_http_client_get_status_code(void*) { return status; }
void esp_http_client_cleanup(void*) { ++closes; }

int main() {
    using namespace task_checklist;
    const std::string base = "https://pie.meetlife.com.cn/pi-api/api/devices/flashduck/checklist";
    assert(api::ChecklistItemsAllUrl() == base);
    assert(api::ChecklistItemUrl("42") == base+"/42");
    assert(api::ChecklistItemCompleteUrl("42") == base+"/42/complete");
    esp_http_client_method_t method;
    assert(!SelectMethod("POST",base,method));
    for (auto const& bad : {base+"/../42",base+"/42?x=y",base+"/00042",std::string("https://example.invalid/x")}) {
        assert(!SelectMethod("DELETE",bad,method));
    }
    auto check = [&](const char* verb, const std::string& url, esp_http_client_method_t expected,
                     int http_status, bool finished, std::string response, bool ok) {
        char key[65]; std::memset(key,'a',64); key[64]=0;
        int got = -1; std::string body;
        headers.clear(); post_length = -1; status = http_status; complete = finished; payload = response;
        assert(SelectMethod(verb,url,method) && method == expected);
        assert(Request(method,url,key,5000,got,body)==ok);
        assert(got == http_status && cfg.method == expected && cfg.disable_auto_redirect);
        assert(cfg.crt_bundle_attach == esp_crt_bundle_attach && cfg.timeout_ms == 5000);
        assert(headers.at("Authorization") == "FlashDuck " + std::string(64,'a'));
        assert(post_length == (expected == HTTP_METHOD_POST ? 0 : -1));
        assert(std::string(key,65) == std::string(65,'\0'));
        if (response.size() <= kMaxResponseBytes) assert(body == response);
        else assert(body.size() == kMaxResponseBytes + 1);
    };
    check("GET",base,HTTP_METHOD_GET,200,true,R"({"code":0,"data":[]})",true);
    check("POST",base+"/42/complete",HTTP_METHOD_POST,200,true,R"({"code":0})",true);
    check("DELETE",base+"/42",HTTP_METHOD_DELETE,403,true,"{}",true);
    check("GET",base,HTTP_METHOD_GET,200,false,"{",false);
    check("GET",base,HTTP_METHOD_GET,200,true,std::string(kMaxResponseBytes+100,'x'),false);
    assert(opens==5 && closes==5);
    std::cout << "PASS: fixed checklist paths, credential headers/TLS settings, zero-byte complete and bounded response\n";
}
