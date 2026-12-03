// Pantalla del traductor Braille: la interfaz normal de XiaoZhi mas un
// panel de sensores a pantalla completa que se muestra u oculta.

#ifndef _BRAILLE_DISPLAY_H_
#define _BRAILLE_DISPLAY_H_

#include "display/lcd_display.h"
#include <string>

class BrailleDisplay : public SpiLcdDisplay {
private:
    lv_obj_t* panel_ = nullptr;
    lv_obj_t* panel_label_ = nullptr;
    bool panel_visible_ = false;

public:
    BrailleDisplay(esp_lcd_panel_io_handle_t io, esp_lcd_panel_handle_t panel,
                   int width, int height, int offset_x, int offset_y,
                   bool mirror_x, bool mirror_y, bool swap_xy)
        : SpiLcdDisplay(io, panel, width, height, offset_x, offset_y, mirror_x, mirror_y, swap_xy) {}

    void SetupUI() override {
        SpiLcdDisplay::SetupUI();
        DisplayLockGuard lock(this);

        panel_ = lv_obj_create(lv_screen_active());
        lv_obj_set_size(panel_, LV_HOR_RES, LV_VER_RES);
        lv_obj_align(panel_, LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_set_style_radius(panel_, 0, 0);
        lv_obj_set_style_border_width(panel_, 0, 0);
        lv_obj_set_style_pad_all(panel_, 4, 0);
        lv_obj_set_style_bg_color(panel_, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(panel_, LV_OPA_COVER, 0);
        lv_obj_remove_flag(panel_, LV_OBJ_FLAG_SCROLLABLE);

        panel_label_ = lv_label_create(panel_);
        lv_obj_set_width(panel_label_, LV_HOR_RES - 8);
        lv_label_set_long_mode(panel_label_, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_color(panel_label_, lv_color_white(), 0);
        lv_obj_set_style_text_line_space(panel_label_, 1, 0);
        lv_label_set_text(panel_label_, "Sensores...");

        lv_obj_add_flag(panel_, LV_OBJ_FLAG_HIDDEN);
    }

    bool PanelVisible() const { return panel_visible_; }

    void SetPanelVisible(bool visible) {
        if (panel_ == nullptr) return;
        DisplayLockGuard lock(this);
        panel_visible_ = visible;
        if (visible) {
            lv_obj_remove_flag(panel_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(panel_);
        } else {
            lv_obj_add_flag(panel_, LV_OBJ_FLAG_HIDDEN);
        }
    }

    void SetPanelText(const std::string& text) {
        if (panel_label_ == nullptr || !panel_visible_) return;
        DisplayLockGuard lock(this);
        lv_label_set_text(panel_label_, text.c_str());
    }
};

#endif // _BRAILLE_DISPLAY_H_
