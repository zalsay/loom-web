#pragma once
#include "lvgl.h"
inline const lv_font_t* fontpack_lv_font_ui(){return nullptr;}
inline const lv_font_t* fontpack_lv_font_get(uint16_t size, uint16_t bpp) {
    static const lv_font_t large{30};
    return size == large.size && bpp == 2 ? &large : nullptr;
}
