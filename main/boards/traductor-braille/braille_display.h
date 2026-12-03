// Pantalla del traductor Braille: la interfaz normal de XiaoZhi mas un
// panel de sensores a pantalla completa (128x160) con 3 temas de color:
// Oceano, Terminal y Lavanda claro. Las 12 entradas se dibujan como dos
// celdas Braille (puntos 1-2-3 a la izquierda, 4-5-6 a la derecha).

#ifndef _BRAILLE_DISPLAY_H_
#define _BRAILLE_DISPLAY_H_

#include "display/lcd_display.h"
#include "lvgl_theme.h"
#include "settings.h"
#include <material_symbols.h>
#include <string>
#include <cstdio>

struct PanelDatos {
    bool total_ok = false;
    float total_a = 0;
    float vbus_v = 0;
    float max_a = 0;
    bool c0_ok = false;
    float c0_a = 0;
    bool temp_ok = false;
    float temp_c = 0;
    bool teclas[12] = {};   // entrada oprimida o salida activa
    int modo = 0;           // 0 normal, 1 escritura, 2 prueba, 3 falla
};

struct TemaPanel {
    const char* nombre;
    uint32_t bg, card, line, mute, off;
    uint32_t total, volt, c0, temp, max, on;
    uint32_t bar1, bar2;
    bool brillo;  // halo alrededor de los puntos activos
};

static const TemaPanel kTemasPanel[] = {
    {"oceano",   0x041a2b, 0x0b2a42, 0x123a58, 0x7fa3bf, 0x2e5878,
                 0x2ef2d0, 0x5cc8ff, 0xff8f70, 0xff5e7a, 0xffd36e, 0x2ef2d0,
                 0x2ef2d0, 0x5cc8ff, true},
    {"terminal", 0x030a05, 0x0b1a10, 0x143022, 0x5f9c72, 0x1f4a2f,
                 0x39ff7a, 0x39ff7a, 0xa6ff4d, 0xffcc33, 0x7dffb0, 0x39ff7a,
                 0x39ff7a, 0xa6ff4d, true},
    {"lavanda",  0xf3f0ff, 0xe4ddff, 0xd3c9fb, 0x6c6391, 0xb3a8e0,
                 0xff2e88, 0x1f8fff, 0xff7a00, 0xe8173b, 0x00a37a, 0x6a3cff,
                 0xff2e88, 0xff7a00, false},
};
static const int kNumTemasPanel = sizeof(kTemasPanel) / sizeof(kTemasPanel[0]);

#define PANEL_BAR_MAX_A      4.0f   // corriente que llena la barra
#define PANEL_ALERTA_A       3.0f   // por encima, la barra se pone roja
#define PANEL_COLOR_ALERTA   0xff3b3b

class BrailleDisplay : public SpiLcdDisplay {
private:
    lv_obj_t* panel_ = nullptr;
    lv_obj_t* bolt_ = nullptr;
    lv_obj_t* total_val_ = nullptr;
    lv_obj_t* total_lbl_ = nullptr;
    lv_obj_t* modo_lbl_ = nullptr;   // etiqueta ESCRITURA / PRUEBA / FALLA
    int modo_ = 0;
    lv_obj_t* bar_bg_ = nullptr;
    lv_obj_t* bar_fill_ = nullptr;
    lv_obj_t* chips_[4] = {};
    lv_obj_t* chip_icon_[4] = {};   // [1] es la bobina (contenedor)
    lv_obj_t* coil_lines_[3] = {};
    lv_obj_t* chip_val_[4] = {};
    lv_obj_t* divider_ = nullptr;
    lv_obj_t* cells_[2] = {};
    lv_obj_t* cell_lbl_[2] = {};
    lv_obj_t* dots_[12] = {};
    bool panel_visible_ = false;
    int tema_ = 0;
    bool teclas_[12] = {};

    static lv_obj_t* Caja(lv_obj_t* parent, int x, int y, int w, int h, int radius) {
        lv_obj_t* o = lv_obj_create(parent);
        lv_obj_remove_style_all(o);
        lv_obj_set_pos(o, x, y);
        lv_obj_set_size(o, w, h);
        lv_obj_set_style_radius(o, radius, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        return o;
    }

    static lv_obj_t* Texto(lv_obj_t* parent, int x, int y, const lv_font_t* font) {
        lv_obj_t* l = lv_label_create(parent);
        lv_obj_set_pos(l, x, y);
        if (font) lv_obj_set_style_text_font(l, font, 0);
        lv_label_set_text(l, "");
        return l;
    }

    const lv_font_t* IconFont() {
        auto t = static_cast<LvglTheme*>(current_theme_);
        return (t && t->icon_font()) ? t->icon_font()->font() : nullptr;
    }

    void Construir() {
        const lv_font_t* icon = IconFont();

        panel_ = Caja(lv_screen_active(), 0, 0, LV_HOR_RES, LV_VER_RES, 0);

        // Rayo de la corriente total (contorno)
        static lv_point_precise_t rayo[] = {
            {9, 0}, {2, 9}, {7, 9}, {6, 16}, {13, 6}, {8, 6}, {9, 0}};
        bolt_ = lv_line_create(panel_);
        lv_line_set_points(bolt_, rayo, 7);
        lv_obj_set_pos(bolt_, 4, 4);
        lv_obj_set_style_line_width(bolt_, 2, 0);
        lv_obj_set_style_line_rounded(bolt_, true, 0);

        total_val_ = Texto(panel_, 24, 3, nullptr);
        total_lbl_ = Texto(panel_, 0, 3, nullptr);
        lv_label_set_text(total_lbl_, "total");
        lv_obj_align(total_lbl_, LV_ALIGN_TOP_RIGHT, -5, 3);

        modo_lbl_ = lv_label_create(panel_);
        lv_obj_set_style_bg_opa(modo_lbl_, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(modo_lbl_, 4, 0);
        lv_obj_set_style_pad_hor(modo_lbl_, 3, 0);
        lv_label_set_text(modo_lbl_, "");
        lv_obj_align(modo_lbl_, LV_ALIGN_TOP_RIGHT, -3, 3);
        lv_obj_add_flag(modo_lbl_, LV_OBJ_FLAG_HIDDEN);

        bar_bg_ = Caja(panel_, 4, 25, 120, 4, 2);
        bar_fill_ = Caja(bar_bg_, 0, 0, 0, 4, 2);
        lv_obj_set_style_bg_grad_dir(bar_fill_, LV_GRAD_DIR_HOR, 0);

        const int cx[4] = {4, 65, 4, 65};
        const int cy[4] = {33, 33, 57, 57};
        for (int i = 0; i < 4; i++) {
            chips_[i] = Caja(panel_, cx[i], cy[i], 59, 22, 6);
            chip_val_[i] = Texto(chips_[i], 18, 1, nullptr);
        }
        // Iconos: voltaje, bobina C0, temperatura, maximo
        chip_icon_[0] = Texto(chips_[0], 2, 2, icon);
        lv_label_set_text(chip_icon_[0], MATERIAL_SYMBOLS_BATTERY_ANDROID_FRAME_BOLT);
        chip_icon_[1] = Caja(chips_[1], 5, 4, 8, 13, 2);
        lv_obj_set_style_bg_opa(chip_icon_[1], LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(chip_icon_[1], 1, 0);
        for (int k = 0; k < 3; k++) {
            coil_lines_[k] = Caja(chip_icon_[1], 0, 3 + k * 3, 8, 1, 0);
        }
        chip_icon_[2] = Texto(chips_[2], 1, 2, icon);
        lv_label_set_text(chip_icon_[2], MATERIAL_SYMBOLS_DEVICE_THERMOSTAT);
        chip_icon_[3] = Texto(chips_[3], 1, 2, icon);
        lv_label_set_text(chip_icon_[3], MATERIAL_SYMBOLS_ARROW_UPWARD);

        divider_ = Caja(panel_, 4, 82, 120, 1, 0);

        for (int c = 0; c < 2; c++) {
            int x0 = c ? 76 : 12;
            cell_lbl_[c] = Texto(panel_, x0 - 10, 82, nullptr);
            lv_obj_set_width(cell_lbl_[c], 60);
            lv_obj_set_style_text_align(cell_lbl_[c], LV_TEXT_ALIGN_CENTER, 0);
            lv_label_set_text(cell_lbl_[c], c ? "Celda 2" : "Celda 1");
            cells_[c] = Caja(panel_, x0 - 6, 101, 52, 57, 7);
            for (int d = 0; d < 6; d++) {
                int col = d < 3 ? 0 : 1, row = d % 3;
                lv_obj_t* dot = Caja(panel_, x0 + 4 + col * 20, 105 + row * 17, 14, 14,
                                     LV_RADIUS_CIRCLE);
                lv_obj_set_style_border_width(dot, 2, 0);
                dots_[c * 6 + d] = dot;
            }
        }
        lv_obj_add_flag(panel_, LV_OBJ_FLAG_HIDDEN);
    }

    void PintarPunto(int i) {
        const TemaPanel& t = kTemasPanel[tema_];
        lv_obj_t* dot = dots_[i];
        if (teclas_[i]) {
            lv_obj_set_style_bg_color(dot, lv_color_hex(t.on), 0);
            lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(dot, lv_color_hex(t.on), 0);
            lv_obj_set_style_shadow_width(dot, t.brillo ? 8 : 0, 0);
            lv_obj_set_style_shadow_color(dot, lv_color_hex(t.on), 0);
            lv_obj_set_style_shadow_opa(dot, LV_OPA_70, 0);
        } else {
            lv_obj_set_style_bg_opa(dot, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_color(dot, lv_color_hex(t.off), 0);
            lv_obj_set_style_shadow_width(dot, 0, 0);
        }
    }

    void AplicarTema() {
        const TemaPanel& t = kTemasPanel[tema_];
        lv_obj_set_style_bg_color(panel_, lv_color_hex(t.bg), 0);
        lv_obj_set_style_line_color(bolt_, lv_color_hex(t.total), 0);
        lv_obj_set_style_text_color(total_val_, lv_color_hex(t.total), 0);
        lv_obj_set_style_text_color(total_lbl_, lv_color_hex(t.mute), 0);
        lv_obj_set_style_bg_color(bar_bg_, lv_color_hex(t.line), 0);
        lv_obj_set_style_bg_color(bar_fill_, lv_color_hex(t.bar1), 0);
        lv_obj_set_style_bg_grad_color(bar_fill_, lv_color_hex(t.bar2), 0);
        const uint32_t col[4] = {t.volt, t.c0, t.temp, t.max};
        for (int i = 0; i < 4; i++) {
            lv_obj_set_style_bg_color(chips_[i], lv_color_hex(t.card), 0);
            lv_obj_set_style_text_color(chip_val_[i], lv_color_hex(col[i]), 0);
        }
        lv_obj_set_style_text_color(chip_icon_[0], lv_color_hex(t.volt), 0);
        lv_obj_set_style_border_color(chip_icon_[1], lv_color_hex(t.c0), 0);
        for (auto l : coil_lines_) lv_obj_set_style_bg_color(l, lv_color_hex(t.c0), 0);
        lv_obj_set_style_text_color(chip_icon_[2], lv_color_hex(t.temp), 0);
        lv_obj_set_style_text_color(chip_icon_[3], lv_color_hex(t.max), 0);
        lv_obj_set_style_bg_color(divider_, lv_color_hex(t.line), 0);
        for (auto c : cells_) lv_obj_set_style_bg_color(c, lv_color_hex(t.card), 0);
        for (auto l : cell_lbl_) lv_obj_set_style_text_color(l, lv_color_hex(t.mute), 0);
        for (int i = 0; i < 12; i++) PintarPunto(i);
        PintarModo();
    }

    void PintarModo() {
        const TemaPanel& t = kTemasPanel[tema_];
        if (modo_ == 0) {
            lv_obj_add_flag(modo_lbl_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(total_lbl_, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        static const char* textos[] = {"", "ESCR", "TEST", "FALLA"};
        uint32_t fondo = modo_ == 1 ? t.on : (modo_ == 2 ? t.c0 : PANEL_COLOR_ALERTA);
        uint32_t texto = modo_ == 3 ? 0xffffff : t.bg;
        lv_label_set_text(modo_lbl_, textos[modo_ & 3]);
        lv_obj_set_style_bg_color(modo_lbl_, lv_color_hex(fondo), 0);
        lv_obj_set_style_text_color(modo_lbl_, lv_color_hex(texto), 0);
        lv_obj_align(modo_lbl_, LV_ALIGN_TOP_RIGHT, -3, 3);
        lv_obj_add_flag(total_lbl_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(modo_lbl_, LV_OBJ_FLAG_HIDDEN);
    }

public:
    BrailleDisplay(esp_lcd_panel_io_handle_t io, esp_lcd_panel_handle_t panel,
                   int width, int height, int offset_x, int offset_y,
                   bool mirror_x, bool mirror_y, bool swap_xy)
        : SpiLcdDisplay(io, panel, width, height, offset_x, offset_y, mirror_x, mirror_y, swap_xy) {}

    void SetupUI() override {
        SpiLcdDisplay::SetupUI();
        Settings settings("braille", false);
        tema_ = settings.GetInt("tema", 0);
        if (tema_ < 0 || tema_ >= kNumTemasPanel) tema_ = 0;
        DisplayLockGuard lock(this);
        Construir();
        AplicarTema();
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

    // Devuelve false si el nombre no existe. Acepta "oceano", "terminal", "lavanda".
    bool SetTema(const std::string& nombre) {
        for (int i = 0; i < kNumTemasPanel; i++) {
            if (nombre == kTemasPanel[i].nombre) {
                SetTemaIndex(i);
                return true;
            }
        }
        return false;
    }

    void SiguienteTema() { SetTemaIndex((tema_ + 1) % kNumTemasPanel); }

    const char* TemaActual() const { return kTemasPanel[tema_].nombre; }

    void SetTemaIndex(int i) {
        if (panel_ == nullptr || i < 0 || i >= kNumTemasPanel) return;
        {
            DisplayLockGuard lock(this);
            tema_ = i;
            AplicarTema();
        }
        Settings settings("braille", true);
        settings.SetInt("tema", i);
    }

    void Actualizar(const PanelDatos& d) {
        if (panel_ == nullptr || !panel_visible_) return;
        char buf[24];
        DisplayLockGuard lock(this);

        if (d.modo != modo_) {
            modo_ = d.modo;
            PintarModo();
        }
        // Con la etiqueta de modo visible se usan 2 decimales para que quepa
        if (d.total_ok) snprintf(buf, sizeof(buf), modo_ ? "%.2f A" : "%.3f A", d.total_a);
        else snprintf(buf, sizeof(buf), "-- A");
        lv_label_set_text(total_val_, buf);

        float frac = d.total_ok ? d.total_a / PANEL_BAR_MAX_A : 0;
        if (frac < 0) frac = 0;
        if (frac > 1) frac = 1;
        lv_obj_set_width(bar_fill_, (int)(120 * frac));
        const TemaPanel& t = kTemasPanel[tema_];
        bool alerta = d.total_ok && d.total_a > PANEL_ALERTA_A;
        lv_obj_set_style_bg_color(bar_fill_, lv_color_hex(alerta ? PANEL_COLOR_ALERTA : t.bar1), 0);
        lv_obj_set_style_bg_grad_color(bar_fill_, lv_color_hex(alerta ? PANEL_COLOR_ALERTA : t.bar2), 0);

        if (d.total_ok) snprintf(buf, sizeof(buf), "%.1fV", d.vbus_v);
        else snprintf(buf, sizeof(buf), "--V");
        lv_label_set_text(chip_val_[0], buf);

        if (d.c0_ok) snprintf(buf, sizeof(buf), "%.2fA", d.c0_a);
        else snprintf(buf, sizeof(buf), "--A");
        lv_label_set_text(chip_val_[1], buf);

        if (d.temp_ok) snprintf(buf, sizeof(buf), "%.1f\xC2\xB0", d.temp_c);
        else snprintf(buf, sizeof(buf), "--\xC2\xB0");
        lv_label_set_text(chip_val_[2], buf);

        snprintf(buf, sizeof(buf), "%.2fA", d.max_a);
        lv_label_set_text(chip_val_[3], buf);

        for (int i = 0; i < 12; i++) {
            if (teclas_[i] != d.teclas[i]) {
                teclas_[i] = d.teclas[i];
                PintarPunto(i);
            }
        }
    }
};

#endif // _BRAILLE_DISPLAY_H_
