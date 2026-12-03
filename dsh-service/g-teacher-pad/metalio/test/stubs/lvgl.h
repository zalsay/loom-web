#pragma once
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <string>
#include <vector>

using lv_color_t = int;
using lv_align_t = int;
using lv_coord_t = int;
struct lv_font_t { uint16_t size; };
struct lv_event_t { void* data; };
using lv_event_cb_t = void (*)(lv_event_t*);
struct StubEvent { lv_event_cb_t callback; int code; void* data; };
struct lv_obj_t {
    lv_obj_t* parent;
    std::vector<lv_obj_t*> children;
    std::string text;
    std::vector<StubEvent> events;
    lv_align_t align = 0;
    int align_x = 0;
    int align_y = 0;
    bool disabled = false;
    uint32_t flags = 0;
    unsigned text_writes = 0;
    unsigned scroll_writes = 0;
    const lv_font_t* font = nullptr;
    int height = 0, scroll_dir = 0, flex_main = 0, long_mode = 0;
};
struct lv_timer_t { void (*callback)(lv_timer_t*); void* data; uint32_t period_ms; };
inline std::vector<lv_timer_t*> stub_timers;
inline lv_timer_t* lv_timer_create(void (*cb)(lv_timer_t*), uint32_t ms, void* data) {
    auto* timer = new lv_timer_t{cb, data, ms};
    stub_timers.push_back(timer);
    return timer;
}
inline void* lv_timer_get_user_data(lv_timer_t* timer) { return timer->data; }
inline void lv_timer_delete(lv_timer_t* timer) {
    auto found = std::find(stub_timers.begin(), stub_timers.end(), timer);
    assert(found != stub_timers.end());
    stub_timers.erase(found);
    delete timer;
}

#define LV_PCT(a) (a)
enum { LV_ALIGN_BOTTOM_MID, LV_ALIGN_TOP_MID, LV_ALIGN_TOP_LEFT, LV_ALIGN_TOP_RIGHT };
enum { LV_OBJ_FLAG_SCROLLABLE = 1, LV_OBJ_FLAG_CLICKABLE = 2, LV_OBJ_FLAG_HIDDEN = 4, LV_OBJ_FLAG_SCROLL_CHAIN_VER = 8,
       LV_OBJ_FLAG_SCROLL_MOMENTUM = 16, LV_OBJ_FLAG_SCROLL_ELASTIC = 32 };
enum { LV_OPA_COVER, LV_LABEL_LONG_WRAP, LV_LABEL_LONG_DOT, LV_TEXT_ALIGN_CENTER, LV_TEXT_ALIGN_RIGHT, LV_STATE_DISABLED };
enum { LV_SIZE_CONTENT = -1, LV_DIR_VER = 1, LV_SCROLLBAR_MODE_AUTO, LV_FLEX_FLOW_ROW,
       LV_FLEX_FLOW_COLUMN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_ANIM_OFF };
enum { LV_EVENT_CLICKED, LV_EVENT_DELETE, LV_EVENT_SCREEN_LOADED, LV_EVENT_SCREEN_UNLOAD_START };
inline lv_color_t lv_color_black() { return 0; }
inline lv_color_t lv_color_white() { return 1; }
inline lv_obj_t* lv_obj_create(lv_obj_t* parent) {
    auto* obj = new lv_obj_t{};
    obj->parent = parent;
    if (parent) parent->children.push_back(obj);
    return obj;
}
inline lv_obj_t* lv_label_create(lv_obj_t* parent) { return lv_obj_create(parent); }
inline lv_obj_t* lv_button_create(lv_obj_t* parent) { return lv_obj_create(parent); }
inline void lv_label_set_text(lv_obj_t* obj, const char* text) {
    obj->text = text;
    ++obj->text_writes;
}
inline void* lv_event_get_user_data(lv_event_t* event) { return event->data; }
inline void lv_obj_add_event_cb(lv_obj_t* obj, lv_event_cb_t cb, int code, void* arg) {
    obj->events.push_back({cb, code, arg});
}
inline bool stub_has_event(const lv_obj_t* obj, int code) {
    return std::any_of(obj->events.begin(), obj->events.end(),
                       [code](const auto& event) { return event.code == code; });
}
inline void stub_send_event(lv_obj_t* obj, int code) {
    const auto callbacks = obj->events;  // A click can delete its own button.
    for (const auto& cb : callbacks) {
        if (cb.code != code) continue;
        lv_event_t event{cb.data};
        cb.callback(&event);
    }
}
inline void lv_obj_clean(lv_obj_t* obj);
inline void destroy(lv_obj_t* obj) {
    stub_send_event(obj, LV_EVENT_DELETE);
    lv_obj_clean(obj);
    delete obj;
}
inline void lv_obj_clean(lv_obj_t* obj) {
    for (auto* child : obj->children) destroy(child);
    obj->children.clear();
}
inline void lv_obj_add_state(lv_obj_t* obj, int state) { obj->disabled = state == LV_STATE_DISABLED; }
inline void lv_obj_remove_state(lv_obj_t* obj, int state) { if (state == LV_STATE_DISABLED) obj->disabled = false; }
inline void lv_obj_align(lv_obj_t* obj, lv_align_t align, int x, int y) {
    obj->align = align;
    obj->align_x = x;
    obj->align_y = y;
}

// Styling and layout are checked separately with real LVGL headers or on hardware.
inline void lv_obj_set_size(lv_obj_t* obj, int, int height) { obj->height = height; }
template<class... T> inline void lv_obj_set_style_bg_color(T...) {}
template<class... T> inline void lv_obj_set_style_border_color(T...) {}
template<class... T> inline void lv_obj_set_style_border_width(T...) {}
template<class... T> inline void lv_obj_set_style_radius(T...) {}
template<class... T> inline void lv_obj_set_style_shadow_width(T...) {}
template<class... T> inline void lv_obj_set_style_pad_all(T...) {}
template<class... T> inline void lv_obj_set_style_text_color(T...) {}
inline void lv_obj_set_style_text_font(lv_obj_t* obj, const lv_font_t* font, int) { obj->font = font; }
template<class... T> inline void lv_obj_set_style_text_align(T...) {}
template<class... T> inline void lv_obj_center(T...) {}
template<class... T> inline void lv_obj_set_style_bg_opa(T...) {}
inline void lv_obj_add_flag(lv_obj_t* obj, uint32_t flag) { obj->flags |= flag; }
inline void lv_obj_clear_flag(lv_obj_t* obj, uint32_t flag) { obj->flags &= ~flag; }
template<class... T> inline void lv_obj_set_width(T...) {}
inline void lv_obj_set_style_width(lv_obj_t*, int, int) {}
inline constexpr int LV_PART_SCROLLBAR = 1;
inline void lv_obj_set_height(lv_obj_t* obj, int h) { obj->height = h; }
inline void lv_label_set_long_mode(lv_obj_t* obj, int mode) { obj->long_mode = mode; }
inline const char* lv_label_get_text(lv_obj_t* obj) { return obj->text.c_str(); }
inline int lv_obj_get_height(lv_obj_t*) { return 800; }
inline void lv_obj_update_layout(lv_obj_t*) {}
inline void lv_obj_set_scroll_dir(lv_obj_t* obj, int dir) { obj->scroll_dir = dir; }
inline void lv_obj_set_scrollbar_mode(lv_obj_t*, int) {}
inline void lv_obj_scroll_to_y(lv_obj_t* obj, int, int) { ++obj->scroll_writes; }
inline void lv_obj_set_flex_flow(lv_obj_t*, int) {}
inline void lv_obj_set_flex_align(lv_obj_t* obj, int main, int, int) { obj->flex_main = main; }
inline void lv_obj_set_style_pad_row(lv_obj_t*, int, int) {}
inline lv_color_t lv_color_hex(unsigned rgb) { return static_cast<lv_color_t>(rgb); }
template<class... T> inline void lv_obj_remove_style_all(T...) {}
