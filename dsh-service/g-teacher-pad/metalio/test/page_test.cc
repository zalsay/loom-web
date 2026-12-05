#include "g_teacher_screen.h"
#include "g_teacher_history.h"
#include "g_teacher_pairing.h"
#include "g_teacher_voice.h"
#include "vk_key_handler.h"
#include "screen_common.h"
#include "assets/lang_config.h"
#include "boot_key_handler.h"
#include "ota_confirm_dialog/ota_confirm_dialog.h"
#include "ota_upgrade_screen/ota_upgrade_screen.h"
#include "standby_screen/standby_screen.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <iostream>
#include <utility>

namespace Lang { const char* CODE = "zh-CN"; }
namespace {
namespace Voice = GTeacherVoice;
namespace History = GTeacherHistory;
std::deque<History::Turn> history;
uint32_t history_revision = 0;
namespace Pair = GTeacherPairing;
int pairing_open_calls = 0;
int pairing_start_calls = 0;
int pairing_close_calls = 0;
bool pairing_open = false;
bool pairing_started = false;
Pair::Snapshot pair_snapshot{Pair::Status::Idle, 0, {}, 0};
int home_requests = 0;
int attach_count = 0;
int cancel_calls = 0;
int poll_calls = 0;
int begin_calls = 0;
uint32_t held = 0;
bool standby = false;
bool ota_confirm = false;
bool ota_upgrade = false;
bool accept_async = true;
Voice::Snapshot snapshot;
VkKeyScreenDesc keys;
std::deque<std::pair<void (*)(void*), void*>> urgent;

void Tick() {
    assert(stub_timers.size() == 1 && stub_timers.front()->period_ms > 0);
    auto* timer = stub_timers.front();
    timer->callback(timer);
}

void RunUrgent() {
    assert(urgent.size() == 1);
    const auto [cb, data] = urgent.front();
    urgent.pop_front();
    cb(data);
}

lv_obj_t* Find(lv_obj_t* obj, const char* title, bool actionable = false) {
    if (obj->flags & LV_OBJ_FLAG_HIDDEN) return nullptr;
    if (obj->text == title && (!actionable || (obj->parent && stub_has_event(obj->parent, LV_EVENT_CLICKED)))) return obj;
    for (auto* child : obj->children) {
        if (auto* match = Find(child, title, actionable)) return match;
    }
    return nullptr;
}

void Has(lv_obj_t* screen, const char* title) { assert(Find(screen, title)); }

void Click(lv_obj_t* screen, const char* title) {
    auto* label = Find(screen, title, true);
    assert(label);
    auto* button = label->parent;
    assert(!button->disabled);
    stub_send_event(button, LV_EVENT_CLICKED);
}

size_t Actions(const lv_obj_t* obj) {
    if (obj->flags & LV_OBJ_FLAG_HIDDEN) return 0;
    size_t count = stub_has_event(obj, LV_EVENT_CLICKED);
    for (auto* child : obj->children) count += Actions(child);
    return count;
}

void ExerciseHeaderNavigation(bool english) {
    auto t = [english](const char* zh, const char* en) { return english ? en : zh; };
    Lang::CODE = t("zh-CN", "en-US");
    const char* home = t("G 老师", "G Teacher");
    const char* exit = t("退出", "Exit");
    const char* back = t("返回", "Back");
    const char* menu = t("菜单", "Menu");
    const char* parents = t("家长设置", "Parent settings");
    const char* projects = t("我的项目", "My projects");
    const char* cards = t("项目卡", "Project cards");
    const std::initializer_list<std::initializer_list<const char*>> paths{
        {}, {menu}, {menu, t("玩小鸭", "Play with the duck")}, {menu, projects},
        {menu, projects, t("接着做", "Keep building")}, {menu, projects, cards},
        {menu, projects, cards, t("纸桥", "Paper bridge")}, {menu, parents},
    };
    for (const auto& path : paths) {
        const auto requests = home_requests;
        auto* screen = GTeacherScreen::Create();
        stub_send_event(screen, LV_EVENT_SCREEN_LOADED);
        for (const auto* link : path) Click(screen, link);
        auto* exit_label = Find(screen, exit, true);
        assert(exit_label && "each G Teacher page has a direct Exit in the header");
        auto* exit_button = exit_label->parent;
        assert(exit_button->align == LV_ALIGN_TOP_LEFT);
        assert(!Find(screen, t("返回桌面", "Back to desktop"), true));
        auto* back_label = Find(screen, back, true);
        if (path.size() == 0) {
            assert(!back_label && Find(screen, menu, true));
        } else {
            assert(back_label && back_label->parent->align == LV_ALIGN_TOP_LEFT);
            assert(exit_button->align_x < back_label->parent->align_x);
            assert(exit_button->align_y == back_label->parent->align_y);
            const auto* destination = path.size() == 1 ? home : *(path.end() - 2);
            Click(screen, back);
            auto* heading = Find(screen, destination);
            assert(heading && !stub_has_event(heading->parent, LV_EVENT_CLICKED));
            assert(home_requests == requests);
            Click(screen, *(path.end() - 1));
        }
        const bool on_parents = path.size() && *(path.end() - 1) == parents;
        assert(pairing_open == on_parents);
        const auto cancelled = cancel_calls;
        const auto closes = pairing_close_calls;
        Click(screen, exit);
        assert(home_requests == requests + 1 && stub_timers.empty());
        assert(cancel_calls == cancelled + 1 && !pairing_open);
        assert(pairing_close_calls == closes + (on_parents ? 1 : 0));
        destroy(screen);
    }
}

void Exercise(bool english) {
    auto t = [english](const char* zh, const char* en) { return english ? en : zh; };
    Lang::CODE = t("zh-CN", "en-US");
    const char* menu = t("菜单", "Menu");
    const char* parents = t("家长设置", "Parent settings");
    const char* projects = t("我的项目", "My projects");
    const char* next = t("接着做", "Keep building");
    const char* cards = t("项目卡", "Project cards");
    const char* duck = t("玩小鸭", "Play with the duck");
    const char* back = t("返回", "Back");

    auto* screen = GTeacherScreen::Create();
    stub_send_event(screen, LV_EVENT_SCREEN_LOADED);
    Has(screen, t("G 老师", "G Teacher"));
    assert(!Find(screen, t("长按实体 AI 键，松手后发送。", "Hold the physical AI button; release to send.")));
    assert(!Find(screen, t("松手后上传录音并直接回答，不先确认转写。",
                           "Releasing sends the recording for an answer without first confirming the transcript.")));
    const char* prompt = t("按住 AI 键说话", "Hold AI to speak");
    Has(screen, prompt);
    const auto* prompt_label = Find(screen, prompt);
    assert(prompt_label->align == LV_ALIGN_TOP_RIGHT);
    assert(prompt_label->align_x == -24 && prompt_label->align_y == 135 + 41);
    assert(!Find(screen, prompt, true));  // Physical key only, no clickable fake mic.

    const auto cancelled = cancel_calls;
    Click(screen, menu);
    assert(cancel_calls == cancelled + 1);
    assert(Actions(screen) == 5); // Two tiles, Parent settings, Back and Exit.
    assert(!Find(screen, t("找队友", "Find teammates")));
    auto* settings = Find(screen, parents, true);
    assert(settings && settings->parent->align == LV_ALIGN_TOP_RIGHT);
    const auto opens = pairing_open_calls;
    const auto starts = pairing_start_calls;
    const auto closes = pairing_close_calls;
    Click(screen, parents);
    assert(pairing_open_calls == opens + 1 && pairing_start_calls == starts);
    assert(Actions(screen) == 2); // Back and Exit until binding status is known.
    Has(screen, t("正在查询绑定状态…", "Checking binding status…"));
    assert(!Find(screen, t("尚未绑定家长账号。", "No parent account is bound.")));
    pair_snapshot.status = Pair::Status::Unbound;
    Tick();
    Has(screen, t("尚未绑定家长账号。", "No parent account is bound."));
    Has(screen, t("绑定后，语音用量计入绑定账号。", "Voice usage is billed to the linked account."));
    assert(Actions(screen) == 3);
    Click(screen, t("获取绑定码", "Get binding code"));
    assert(pairing_start_calls == starts + 1);
    Has(screen, t("正在获取绑定码…", "Getting a binding code…"));
    pair_snapshot = {Pair::Status::Pending, 7, "0042", 180};
    Tick();
    Has(screen, "0042");
    Has(screen, t("180 秒后自动换码", "New code in 180 sec"));
    Has(screen, t("网页「我的设备」中，\n把下方数字填入「赛博鸭绑定码」。",
                  "Open My Devices (我的设备).\nEnter this code under 赛博鸭绑定码."));
    Click(screen, back);
    assert(pairing_close_calls == closes + 1 && !pairing_open && !Find(screen, "0042"));

    Click(screen, projects);
    assert(Actions(screen) == 4); // No share, storage or phone-photo actions.
    Click(screen, next);
    Has(screen, t("还没有回复。", "No replies yet."));
    Click(screen, back);
    Click(screen, cards);
    Has(screen, t("示例卡片", "Sample cards"));
    Click(screen, t("纸桥", "Paper bridge"));
    assert(Actions(screen) == 2);
    Click(screen, back);
    Has(screen, t("示例卡片", "Sample cards"));
    Click(screen, back);
    Click(screen, back);

    Click(screen, duck);
    assert(Actions(screen) == 7);
    Has(screen, t("练习模式 · 未连接小鸭", "Practice mode · No duck connected"));
    Click(screen, t("向左看", "Look left"));
    Click(screen, t("小幅", "Slight turn"));
    Has(screen, t("稍向左", "Slightly left"));
    Click(screen, t("向右看", "Look right"));
    Has(screen, t("稍向右", "Slightly right"));
    Click(screen, t("大幅", "Wide turn"));
    assert(!Find(screen, t("稍向右", "Slightly right")));
    Click(screen, t("回正", "Center"));
    Click(screen, back);
    Click(screen, back);
    Has(screen, prompt);
    Click(screen, t("退出", "Exit"));
    assert(home_requests == attach_count && stub_timers.empty());
    destroy(screen);
}

void PairingLifecycle() {
    Lang::CODE = "en-US";
    auto* screen = GTeacherScreen::Create();
    stub_send_event(screen, LV_EVENT_SCREEN_LOADED);
    const auto opens = pairing_open_calls;
    const auto starts = pairing_start_calls;
    const auto closes = pairing_close_calls;
    const auto begins = begin_calls;
    Click(screen, "Menu");
    held = 30;
    assert(keys.on_boot_long_press()); // Queued before entering pairing.
    Click(screen, "Parent settings");
    assert(pairing_open_calls == opens + 1 && !pairing_started && pairing_start_calls == starts);
    RunUrgent();
    assert(begin_calls == begins);
    held = 31;
    assert(keys.on_boot_long_press()); // Consumed in pairing; no work queued.
    GTeacherScreen::StartHeld(held);    // Direct LVGL path is blocked too.
    assert(urgent.empty() && begin_calls == begins);

    pair_snapshot.status = Pair::Status::Offline;
    Tick();
    Has(screen, "Device offline. Connect to Wi-Fi first.");
    Click(screen, "Check binding again");
    assert(pairing_open_calls == opens + 2 && pairing_start_calls == starts);
    pair_snapshot.status = Pair::Status::Unbound;
    Tick();
    Click(screen, "Get binding code");
    assert(pairing_start_calls == starts + 1);
    pair_snapshot.status = Pair::Status::Unavailable;
    Tick();
    Click(screen, "Try again for a code");
    assert(pairing_start_calls == starts + 2);
    pair_snapshot.status = Pair::Status::RateLimited;
    Tick();
    Has(screen, "Too many attempts. Please wait.");
    assert(Actions(screen) == 2);
    pair_snapshot = {Pair::Status::Pending, 42, "0007", 180};
    Tick();
    auto* digits = Find(screen, "0007");
    auto* countdown = Find(screen, "New code in 180 sec");
    assert(digits && countdown);
    const auto digit_writes = digits->text_writes;
    const auto countdown_writes = countdown->text_writes;
    Tick();
    assert(digits->text_writes == digit_writes && countdown->text_writes == countdown_writes);
    // Read may update TTL or hide an expired code without incrementing revision.
    pair_snapshot.remaining_seconds = 179;
    Tick();
    Has(screen, "New code in 179 sec");
    assert(digits->text_writes == digit_writes && countdown->text_writes == countdown_writes + 1);
    pair_snapshot.remaining_seconds = 0;
    Tick();
    assert(!Find(screen, "0007") && !Find(screen, "New code in 179 sec"));
    pair_snapshot.status = Pair::Status::Checking;
    Tick();
    Has(screen, "Getting a binding code…");
    pair_snapshot = {Pair::Status::Pending, 42, "0108", 180};
    Tick();
    Has(screen, "0108");
    pair_snapshot.status = Pair::Status::Bound;
    Tick();
    Has(screen, "A parent account is bound.");
    assert(Actions(screen) == 2 && !Find(screen, "0108"));

    // Obscuring an active code closes it. Returning only re-checks status.
    pair_snapshot = {Pair::Status::Pending, 43, "0924", 180};
    Tick();
    Has(screen, "0924");
    for (bool* obscures : {&standby, &ota_confirm, &ota_upgrade}) {
        *obscures = true;
        const auto before_close = pairing_close_calls;
        Tick();
        Tick();
        assert(pairing_close_calls == before_close + 1 && !pairing_open && !Find(screen, "0924"));
        *obscures = false;
        Tick();
        assert(pairing_open && !pairing_started && pairing_start_calls == starts + 2);
        Has(screen, "Checking binding status…");
    }
    assert(pairing_close_calls == closes + 3);
    pair_snapshot.status = Pair::Status::Unbound;
    Tick();
    Click(screen, "Get binding code");
    pair_snapshot = {Pair::Status::Pending, 44, "0124", 180};
    Tick();
    Has(screen, "0124");
    // A power/OTA callback may open and close the overlay between LVGL ticks.
    Pair::Close();
    Tick();
    assert(!Find(screen, "0124") && pairing_open && !pairing_started);
    Has(screen, "Checking binding status…");
    assert(pairing_start_calls == starts + 3);
    assert(!keys.on_key("vk_home"));
    Tick();
    assert(pairing_close_calls == closes + 5 && !pairing_open);
    stub_send_event(screen, LV_EVENT_SCREEN_UNLOAD_START);
    assert(pairing_close_calls == closes + 5 && stub_timers.empty());
    stub_send_event(screen, LV_EVENT_SCREEN_LOADED);
    Tick();
    assert(pairing_open && !pairing_started);
    destroy(screen);
    assert(pairing_close_calls == closes + 6 && !pairing_open && stub_timers.empty());
    assert(begin_calls == begins && urgent.empty());
}

void VoiceLifecycle() {
    Lang::CODE = "en-US";
    auto* screen = GTeacherScreen::Create();
    assert(stub_timers.empty());
    held = 10;
    GTeacherScreen::StartHeld(held);
    assert(begin_calls == 0);  // Not loaded yet.
    stub_send_event(screen, LV_EVENT_SCREEN_LOADED);
    Tick();
    assert(poll_calls == 1);

    assert(keys.on_boot_long_press());
    held = 0;
    RunUrgent();
    assert(begin_calls == 0);  // Released before display callback.

    held = 11;
    accept_async = false;
    assert(keys.on_boot_long_press());
    assert(urgent.empty() && begin_calls == 0);
    accept_async = true;
    Click(screen, "Menu");
    Tick();
    assert(poll_calls == 1); // Timer still exists, but only the voice homepage polls.
    assert(keys.on_boot_long_press());
    RunUrgent();
    Has(screen, "Hold AI to speak");
    Has(screen, "Opening microphone…");
    assert(begin_calls == 1); // Accepted press navigates to voice from a subpage.

    snapshot.status = Voice::Status::Playing;
    ++snapshot.revision;
    std::strcpy(snapshot.transcript, "paper bridge");
    const std::string answer = std::string(1024, 'a') + "\nWrap around the bridge.";
    std::strcpy(snapshot.reply, answer.c_str());
    for (bool* obscures : {&standby, &ota_confirm, &ota_upgrade}) {
        *obscures = true;
        Tick();
        assert(keys.on_boot_long_press());
        RunUrgent();
        assert(poll_calls == 1 && begin_calls == 1);
        assert(!Find(screen, "paper bridge"));
        *obscures = false;
    }
    Tick();
    Has(screen, "Playing the reply…");
    assert(!Find(screen, "Hold AI to speak"));
    auto* user_text = Find(screen, "paper bridge");
    auto* answer_text = Find(screen, answer.c_str());
    assert(user_text && answer_text);
    auto* user_row = user_text->parent->parent;
    auto* answer_row = answer_text->parent->parent;
    assert(user_row->parent == answer_row->parent);
    auto* chat = user_row->parent;
    assert((chat->flags & LV_OBJ_FLAG_SCROLLABLE) && chat->scroll_dir == LV_DIR_VER);
    assert(chat->flags & LV_OBJ_FLAG_CLICKABLE);
    for (auto* text : {user_text, answer_text}) {
        assert(text->font && text->font->size == 30);
        assert(text->flags & LV_OBJ_FLAG_CLICKABLE);
        for (auto* obj = text; obj != chat; obj = obj->parent) {
            assert(obj->flags & LV_OBJ_FLAG_SCROLL_CHAIN_VER);
            assert(!(obj->flags & LV_OBJ_FLAG_SCROLLABLE)); // One shared scrolling viewport.
        }
    }
    assert(Find(screen, "Me")->parent == user_text->parent);
    assert(Find(screen, "G Teacher")->parent != answer_text->parent); // Header is separate.
    assert(answer_text->parent->children.front()->text == "G Teacher");
    assert(user_row->flex_main == LV_FLEX_ALIGN_END && answer_row->flex_main == LV_FLEX_ALIGN_START);
    assert(user_text->long_mode == LV_LABEL_LONG_WRAP && answer_text->long_mode == LV_LABEL_LONG_WRAP);
    assert(user_text->height == LV_SIZE_CONTENT && answer_text->height == LV_SIZE_CONTENT);
    assert(Find(screen, "Playing the reply…")->parent == chat->parent);
    const auto scrolls = chat->scroll_writes;
    snapshot.status = Voice::Status::Done;
    ++snapshot.revision;
    Tick();
    auto* finished = Find(screen, "Playback finished.");
    assert(finished && finished->align == LV_ALIGN_BOTTOM_MID && finished->align_y == -68);
    assert(finished->parent == chat->parent && chat->align_y + chat->height < 800 + finished->align_y - finished->height);
    assert(!Find(screen, "Playing the reply…"));
    assert(chat->scroll_writes == scrolls); // Completing playback must not move a scrolled view.

    held = 12;
    assert(keys.on_boot_long_press());
    assert(!keys.on_key("vk_home")); // Factory still handles navigation.
    const auto after_home = cancel_calls;
    Tick();
    assert(poll_calls == 3);
    stub_send_event(screen, LV_EVENT_SCREEN_UNLOAD_START);
    assert(stub_timers.empty() && cancel_calls == after_home + 1);
    stub_send_event(screen, LV_EVENT_SCREEN_LOADED);
    RunUrgent();
    assert(begin_calls == 1);  // Callback from the last epoch cannot restart voice.
    Tick();
    assert(poll_calls == 4 && !Find(screen, "paper bridge") && !Find(screen, answer.c_str()));
    const std::pair<Voice::Status, const char*> binding_messages[] = {
        {Voice::Status::NotBound, "Bind this device in Menu > Parent settings first."},
        {Voice::Status::BindingUnavailable, "Binding could not be confirmed. Try again shortly."},
        {Voice::Status::QuotaLimited, "Balance or voice usage limit reached. Ask a parent to check."},
        {Voice::Status::Offline, "Connect to Wi-Fi, then hold the AI button again."},
    };
    for (const auto& [status, message] : binding_messages) {
        snapshot.status = status;
        ++snapshot.revision;
        Tick();
        Has(screen, message);
        assert(!Find(screen, "Playback finished."));
    }
    destroy(screen);  // Active deletion is also a cleanup boundary.
    assert(stub_timers.empty() && urgent.empty() && cancel_calls == after_home + 2);
}
}  // namespace

void ScreenRequestHome() { ++home_requests; }
bool ScreenLvAsyncUrgent(void (*cb)(void*), void* data) {
    if (!accept_async) return false;
    urgent.emplace_back(cb, data);
    return true;
}
uint32_t BootKey_GetHoldId() { return held; }
bool StandbyScreen::IsActive() { return standby; }
bool OtaConfirmDialog::IsActive() { return ota_confirm; }
bool OtaUpgradeScreen::IsActive() { return ota_upgrade; }

void Pair::Open() {
    ++pairing_open_calls;
    assert(!pairing_started);
    pairing_open = true;
    pair_snapshot = {Status::Checking, pair_snapshot.revision + 1, {}, 0};
}
void Pair::Start() {
    ++pairing_start_calls;
    assert(pairing_open);
    pairing_started = true;
    pair_snapshot = {Status::Checking, pair_snapshot.revision + 1, {}, 0};
}
void Pair::Close() {
    ++pairing_close_calls;
    assert(pairing_open);
    pairing_open = false;
    pairing_started = false;
    pair_snapshot = {Status::Idle, pair_snapshot.revision + 1, {}, 0};
}
Pair::Snapshot Pair::Read() { return pair_snapshot; }

void Voice::Begin(uint32_t hold) {
    assert(hold && hold == held);
    ++begin_calls;
    snapshot.status = Status::Starting;
    ++snapshot.revision;
}
void Voice::Poll() { ++poll_calls; }
Voice::Snapshot Voice::Read() { return snapshot; }
void Voice::Cancel() {
    ++cancel_calls;
    snapshot.status = Status::Idle;
    ++snapshot.revision;
    snapshot.transcript[0] = '\0';
    snapshot.reply[0] = '\0';
}
EpdStatusBar ScreenCreateStatusBar(lv_obj_t*) {
    EpdStatusBar bar{};
    bar.height = 41;
    return bar;
}
void VkKey_AttachScreen(lv_obj_t* screen, const char* id, const VkKeyScreenDesc& desc) {
    assert(screen->parent == nullptr && !std::strcmp(id, "g_teacher"));
    assert(desc.factory == GTeacherScreen::Create);
    assert(desc.on_key && desc.on_key_long_press && !desc.on_key_press_up);
    assert(desc.on_boot_long_press && !desc.on_boot_press_down && !desc.on_boot_press_up && !desc.on_boot_click);
    keys = desc;
    ++attach_count;
}

void HistoryPaging() {
    Lang::CODE = "en-US";
    auto* screen = GTeacherScreen::Create();
    stub_send_event(screen, LV_EVENT_SCREEN_LOADED);
    Has(screen, "Hold AI to speak");
    assert(!Find(screen, "Older"));
    for (int i = 0; i < 20; ++i) {
        History::Turn t;
        std::strcpy(t.transcript, ("Question " + std::to_string(i)).c_str());
        std::strcpy(t.reply, ("Answer " + std::to_string(i)).c_str());
        history.push_front(t);
    }
    ++history_revision;
    Tick();
    Has(screen, "Question 19");
    Has(screen, "Answer 19");
    Has(screen, "1 / 20");
    assert(!Find(screen, "Hold AI to speak") && !Find(screen, "Answer 18"));
    assert(Find(screen, "Newer", true)->parent->disabled);
    for (int i = 18; i >= 0; --i) {
        Click(screen, "Older");
        Has(screen, ("Answer " + std::to_string(i)).c_str());
        assert(!Find(screen, ("Answer " + std::to_string(i+1)).c_str()));
    }
    Has(screen, "20 / 20");
    assert(Find(screen, "Older", true)->parent->disabled);
    Click(screen, "Newer");
    Has(screen, "Answer 1");
    snapshot.status = Voice::Status::Sending;
    ++snapshot.revision;
    // Even a click delivered before the timer must not turn the page.
    stub_send_event(Find(screen, "Newer", true)->parent, LV_EVENT_CLICKED);
    Has(screen, "Answer 1");
    assert(Find(screen, "Newer", true)->parent->disabled);
    History::Turn newest;
    std::strcpy(newest.transcript, "New question");
    std::strcpy(newest.reply, "New answer");
    history.pop_back();
    history.push_front(newest);
    ++history_revision;
    snapshot.status = Voice::Status::Playing;
    ++snapshot.revision;
    ++snapshot.completed;
    snapshot.saved = true;
    std::strcpy(snapshot.transcript, newest.transcript);
    std::strcpy(snapshot.reply, newest.reply);
    Tick();
    Has(screen, "New answer");
    Has(screen, "1 / 20");
    snapshot.status = Voice::Status::Done;
    ++snapshot.revision;
    Tick();
    Click(screen, "Older");
    Has(screen, "Answer 19");
    assert(!Find(screen, "Playback finished."));
    stub_send_event(screen, LV_EVENT_SCREEN_UNLOAD_START);
    destroy(screen);
    history.clear();
    ++history_revision;
}

void History::RequestLoad() {}
History::Snapshot History::Read(size_t index, Turn& turn) {
    turn = history.empty() ? Turn{} : history[std::min(history.size()-1, index)];
    return {history.size(), history_revision};
}

int main(int argc, char** argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--history-only")) {
        HistoryPaging();
        std::cout << "PASS: local turn paging and prompt visibility\n";
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--header-nav-only")) {
        ExerciseHeaderNavigation(false);
        ExerciseHeaderNavigation(true);
        assert(home_requests == 16);
        std::cout << "PASS: header Exit and Back on all eight G Teacher pages (Chinese and English)\n";
        return 0;
    }
    assert(argc == 1);
    Exercise(false);
    Exercise(true);
    assert(attach_count == 2 && home_requests == 2);
    std::cout << "PASS: G Teacher page navigation and binding flow (Chinese and English)\n";
    PairingLifecycle();
    std::cout << "PASS: explicit pairing, expiry and rotation, no redraw on idle, AI suppression and teardown\n";
    VoiceLifecycle();
    HistoryPaging();
    std::cout << "PASS: physical AI key, voice status, overlay guards, HOME, unload and teardown\n";
}
