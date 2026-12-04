// Pantalla del traductor Braille (128x160): interfaz normal de XiaoZhi mas
// dos pantallas propias, con 3 temas de color (oceano, terminal, lavanda):
//  - Variables: 4 indicadores de arco (corriente total, voltaje del bus,
//    corriente de un punto y temperatura).
//  - Escritura: celdas de las teclas en espejo (arriba) y celdas de lectura
//    (abajo), con el numero de cada punto y el caracter debajo de cada celda.

#ifndef _BRAILLE_DISPLAY_H_
#define _BRAILLE_DISPLAY_H_

#include "display/lcd_display.h"
#include "lvgl_theme.h"
#include "settings.h"
#include "config.h"
#include <material_symbols.h>
#include <string>
#include <cstdio>

enum PantallaBraille { kPantallaNinguna = 0, kPantallaVariables = 1, kPantallaEscritura = 2 };

struct PanelDatos {
    // Variables
    bool total_ok = false;
    float total_a = 0;
    float vbus_v = 0;
    bool punto_ok = false;
    float punto_a = 0;
    bool temp_ok = false;
    float temp_c = 0;
    int modo = 0;                  // 0 normal, 1 escritura, 2 prueba, 3 falla
    // Escritura: bit n = punto n+1
    uint8_t entrada[2] = {};       // celdas de las teclas
    uint8_t salida[2] = {};        // celdas de lectura
    std::string letra_entrada[2];  // caracter que se esta formando
    std::string letra_salida[2];   // caracter que muestran los puntos
};

struct TemaPanel {
    const char* nombre;
    uint32_t bg, card, line, mute, off;
    uint32_t total, volt, punto, temp, on, inp;
    bool brillo;  // halo alrededor de los puntos activos
};

static const TemaPanel kTemasPanel[] = {
    {"oceano",   0x041a2b, 0x0b2a42, 0x123a58, 0x7fa3bf, 0x2e5878,
                 0x2ef2d0, 0x5cc8ff, 0xff8f70, 0xff5e7a, 0x2ef2d0, 0xffd36e, true},
    {"terminal", 0x030a05, 0x0b1a10, 0x143022, 0x5f9c72, 0x1f4a2f,
                 0x39ff7a, 0x39ff7a, 0xa6ff4d, 0xffcc33, 0x39ff7a, 0xffcc33, true},
    {"lavanda",  0xf3f0ff, 0xe4ddff, 0xd3c9fb, 0x6c6391, 0xb3a8e0,
                 0xff2e88, 0x1f8fff, 0xff7a00, 0xe8173b, 0x6a3cff, 0xff7a00, false},
};
static const int kNumTemasPanel = sizeof(kTemasPanel) / sizeof(kTemasPanel[0]);

// Escalas de los indicadores y color de alerta
#define VAR_ESCALA_TOTAL_A   LIMITE_CORRIENTE_TOTAL_A
#define VAR_ESCALA_VBUS_V    15.0f
#define VAR_ESCALA_PUNTO_A   0.82f
#define VAR_ESCALA_TEMP_C    80.0f
#define VAR_ALERTA_FRACCION  0.9f     // rojo al llegar al 90 % del limite de proteccion
#define PANEL_COLOR_ALERTA   0xff3b3b

class BrailleDisplay : public SpiLcdDisplay {
private:
    struct Punto { lv_obj_t* circulo; lv_obj_t* numero; };
    struct Celda { lv_obj_t* caja; Punto puntos[6]; };

    int pantalla_ = kPantallaNinguna;
    int tema_ = 0;

    // Variables
    lv_obj_t* var_ = nullptr;
    lv_obj_t* arcos_[4] = {};
    lv_obj_t* valores_[4] = {};
    lv_obj_t* nombres_[4] = {};
    lv_obj_t* rayo_ = nullptr;
    lv_obj_t* icono_volt_ = nullptr;
    lv_obj_t* icono_temp_ = nullptr;
    lv_obj_t* punto_anillo_ = nullptr;
    lv_obj_t* punto_centro_ = nullptr;
    lv_obj_t* modo_lbl_ = nullptr;
    int modo_ = -1;

    // Escritura
    lv_obj_t* esc_ = nullptr;
    lv_obj_t* rot_esc_ = nullptr;
    lv_obj_t* rot_lec_ = nullptr;
    lv_obj_t* flecha_esc_ = nullptr;
    lv_obj_t* flecha_lec_ = nullptr;
    lv_obj_t* lapiz_ = nullptr;
    Celda entrada_[2];               // [0] = celda 1 (derecha), [1] = celda 2 (izquierda)
    Celda salida_[2];                // [0] = celda 1 (izquierda), [1] = celda 2 (derecha)
    lv_obj_t* letra_ent_[2] = {};
    lv_obj_t* letra_sal_[2] = {};
    uint8_t ent_prev_[2] = {0xFF, 0xFF};
    uint8_t sal_prev_[2] = {0xFF, 0xFF};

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

    static lv_obj_t* Texto(lv_obj_t* parent, int x, int y, const lv_font_t* font, int ancho = 0) {
        lv_obj_t* l = lv_label_create(parent);
        lv_obj_set_pos(l, x, y);
        if (font) lv_obj_set_style_text_font(l, font, 0);
        if (ancho > 0) {
            lv_obj_set_width(l, ancho);
            lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        }
        lv_label_set_text(l, "");
        return l;
    }

    const lv_font_t* IconFont() {
        auto t = static_cast<LvglTheme*>(current_theme_);
        return (t && t->icon_font()) ? t->icon_font()->font() : nullptr;
    }

    // ---------- Construccion: Variables ----------
    void ConstruirVariables() {
        const lv_font_t* icon = IconFont();
        var_ = Caja(lv_screen_active(), 0, 0, LV_HOR_RES, LV_VER_RES, 0);
        static const char* const nombres[4] = {"Total A", "Bus V", "Punto A", "Temp"};
        for (int i = 0; i < 4; i++) {
            int cx = (i % 2) ? 96 : 32;
            int cy = (i < 2) ? 32 : 111;
            lv_obj_t* a = lv_arc_create(var_);
            lv_obj_remove_style_all(a);
            lv_obj_set_size(a, 54, 54);
            lv_obj_set_pos(a, cx - 27, cy - 27);
            lv_arc_set_bg_angles(a, 135, 45);
            lv_arc_set_range(a, 0, 1000);
            lv_arc_set_value(a, 0);
            lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
            for (lv_part_t part : {LV_PART_MAIN, LV_PART_INDICATOR}) {
                lv_obj_set_style_arc_width(a, 6, part);
                lv_obj_set_style_arc_rounded(a, true, part);
                lv_obj_set_style_arc_opa(a, LV_OPA_COVER, part);
            }
            arcos_[i] = a;
            valores_[i] = Texto(var_, cx - 30, cy - 5, nullptr, 60);
            nombres_[i] = Texto(var_, cx - 32, cy + 21, nullptr, 64);
            lv_label_set_text(nombres_[i], nombres[i]);
        }
        // Iconos dentro de cada arco
        static lv_point_precise_t rayo[] = {
            {7, 0}, {2, 7}, {6, 7}, {5, 13}, {11, 5}, {7, 5}, {7, 0}};
        rayo_ = lv_line_create(var_);
        lv_line_set_points(rayo_, rayo, 7);
        lv_obj_set_pos(rayo_, 32 - 6, 32 - 20);
        lv_obj_set_style_line_width(rayo_, 2, 0);
        lv_obj_set_style_line_rounded(rayo_, true, 0);

        icono_volt_ = Texto(var_, 96 - 27, 32 - 22, icon, 54);
        lv_label_set_text(icono_volt_, MATERIAL_SYMBOLS_BATTERY_ANDROID_FRAME_BOLT);

        punto_anillo_ = Caja(var_, 32 - 6, 111 - 20, 12, 12, LV_RADIUS_CIRCLE);
        lv_obj_set_style_bg_opa(punto_anillo_, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(punto_anillo_, 1, 0);
        punto_centro_ = Caja(var_, 32 - 3, 111 - 17, 6, 6, LV_RADIUS_CIRCLE);

        icono_temp_ = Texto(var_, 96 - 27, 111 - 22, icon, 54);
        lv_label_set_text(icono_temp_, MATERIAL_SYMBOLS_DEVICE_THERMOSTAT);

        // Etiqueta de modo (TEST / FALLA) entre las dos filas
        modo_lbl_ = lv_label_create(var_);
        lv_obj_set_style_bg_opa(modo_lbl_, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(modo_lbl_, 4, 0);
        lv_obj_set_style_pad_hor(modo_lbl_, 4, 0);
        lv_label_set_text(modo_lbl_, "");
        lv_obj_align(modo_lbl_, LV_ALIGN_TOP_MID, 0, 72);
        lv_obj_add_flag(modo_lbl_, LV_OBJ_FLAG_HIDDEN);

        lv_obj_add_flag(var_, LV_OBJ_FLAG_HIDDEN);
    }

    // ---------- Construccion: Escritura ----------
    // espejo = true: punto 1 arriba a la derecha (como se escribe)
    void CrearCelda(Celda& c, int x, int y, bool espejo) {
        c.caja = Caja(esc_, x, y, 43, 51, 7);
        for (int d = 0; d < 6; d++) {
            bool izquierda = (d < 3) ? !espejo : espejo;
            int px = x + (izquierda ? 4 : 24);
            int py = y + 2 + (d % 3) * 16;
            lv_obj_t* circ = Caja(esc_, px, py, 15, 15, LV_RADIUS_CIRCLE);
            lv_obj_set_style_border_width(circ, 1, 0);
            lv_obj_add_flag(circ, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
            lv_obj_t* num = lv_label_create(circ);
            char t[2] = {(char)('1' + d), 0};
            lv_label_set_text(num, t);
            lv_obj_center(num);
            c.puntos[d] = {circ, num};
        }
    }

    void ConstruirEscritura() {
        const lv_font_t* icon = IconFont();
        esc_ = Caja(lv_screen_active(), 0, 0, LV_HOR_RES, LV_VER_RES, 0);

        rot_esc_ = Texto(esc_, 4, -2, nullptr);
        lv_label_set_text(rot_esc_, "Escritura");
        flecha_esc_ = Texto(esc_, 0, 0, icon);
        lv_label_set_text(flecha_esc_, MATERIAL_SYMBOLS_ARROW_BACK);
        lv_obj_align_to(flecha_esc_, rot_esc_, LV_ALIGN_OUT_RIGHT_MID, 4, 1);
        lapiz_ = Texto(esc_, 110, 0, icon);
        lv_label_set_text(lapiz_, MATERIAL_SYMBOLS_EDIT_SQUARE);

        // Teclas en espejo: celda 1 a la derecha, celda 2 a la izquierda
        CrearCelda(entrada_[0], 68, 13, true);
        CrearCelda(entrada_[1], 17, 13, true);
        letra_ent_[0] = Texto(esc_, 89 - 20, 61, nullptr, 40);
        letra_ent_[1] = Texto(esc_, 38 - 20, 61, nullptr, 40);

        rot_lec_ = Texto(esc_, 4, 76, nullptr);
        lv_label_set_text(rot_lec_, "Lectura");
        flecha_lec_ = Texto(esc_, 0, 0, icon);
        lv_label_set_text(flecha_lec_, MATERIAL_SYMBOLS_ARROW_FORWARD);
        lv_obj_align_to(flecha_lec_, rot_lec_, LV_ALIGN_OUT_RIGHT_MID, 4, 1);

        // Lectura: celda 1 a la izquierda, celda 2 a la derecha
        CrearCelda(salida_[0], 17, 94, false);
        CrearCelda(salida_[1], 68, 94, false);
        letra_sal_[0] = Texto(esc_, 38 - 20, 142, nullptr, 40);
        letra_sal_[1] = Texto(esc_, 89 - 20, 142, nullptr, 40);

        lv_obj_add_flag(esc_, LV_OBJ_FLAG_HIDDEN);
    }

    // ---------- Pintado ----------
    void PintarPunto(const Punto& p, bool activo, uint32_t color) {
        const TemaPanel& t = kTemasPanel[tema_];
        if (activo) {
            lv_obj_set_style_bg_color(p.circulo, lv_color_hex(color), 0);
            lv_obj_set_style_bg_opa(p.circulo, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(p.circulo, lv_color_hex(color), 0);
            lv_obj_set_style_shadow_width(p.circulo, t.brillo ? 6 : 0, 0);
            lv_obj_set_style_shadow_color(p.circulo, lv_color_hex(color), 0);
            lv_obj_set_style_shadow_opa(p.circulo, LV_OPA_60, 0);
            lv_obj_set_style_text_color(p.numero, lv_color_hex(t.bg), 0);
        } else {
            lv_obj_set_style_bg_opa(p.circulo, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_color(p.circulo, lv_color_hex(t.off), 0);
            lv_obj_set_style_shadow_width(p.circulo, 0, 0);
            lv_obj_set_style_text_color(p.numero, lv_color_hex(t.mute), 0);
        }
    }

    void PintarCelda(Celda& c, uint8_t puntos, uint32_t color) {
        lv_obj_set_style_bg_color(c.caja, lv_color_hex(kTemasPanel[tema_].card), 0);
        for (int d = 0; d < 6; d++) PintarPunto(c.puntos[d], (puntos >> d) & 1, color);
    }

    void PintarModo(int modo) {
        if (modo != 2 && modo != 3) {
            lv_obj_add_flag(modo_lbl_, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        const TemaPanel& t = kTemasPanel[tema_];
        lv_label_set_text(modo_lbl_, modo == 3 ? "FALLA" : "TEST");
        lv_obj_set_style_bg_color(modo_lbl_, lv_color_hex(modo == 3 ? PANEL_COLOR_ALERTA : t.punto), 0);
        lv_obj_set_style_text_color(modo_lbl_, lv_color_hex(modo == 3 ? 0xffffff : t.bg), 0);
        lv_obj_align(modo_lbl_, LV_ALIGN_TOP_MID, 0, 72);
        lv_obj_remove_flag(modo_lbl_, LV_OBJ_FLAG_HIDDEN);
    }

    void AplicarTema() {
        const TemaPanel& t = kTemasPanel[tema_];
        // Variables
        lv_obj_set_style_bg_color(var_, lv_color_hex(t.bg), 0);
        const uint32_t col[4] = {t.total, t.volt, t.punto, t.temp};
        for (int i = 0; i < 4; i++) {
            lv_obj_set_style_arc_color(arcos_[i], lv_color_hex(t.line), LV_PART_MAIN);
            lv_obj_set_style_arc_color(arcos_[i], lv_color_hex(col[i]), LV_PART_INDICATOR);
            lv_obj_set_style_text_color(valores_[i], lv_color_hex(col[i]), 0);
            lv_obj_set_style_text_color(nombres_[i], lv_color_hex(t.mute), 0);
        }
        lv_obj_set_style_line_color(rayo_, lv_color_hex(t.total), 0);
        lv_obj_set_style_text_color(icono_volt_, lv_color_hex(t.volt), 0);
        lv_obj_set_style_border_color(punto_anillo_, lv_color_hex(t.punto), 0);
        lv_obj_set_style_bg_color(punto_centro_, lv_color_hex(t.punto), 0);
        lv_obj_set_style_text_color(icono_temp_, lv_color_hex(t.temp), 0);
        PintarModo(modo_);
        // Escritura
        lv_obj_set_style_bg_color(esc_, lv_color_hex(t.bg), 0);
        for (auto l : {rot_esc_, rot_lec_, flecha_esc_, flecha_lec_}) {
            lv_obj_set_style_text_color(l, lv_color_hex(t.mute), 0);
        }
        lv_obj_set_style_text_color(lapiz_, lv_color_hex(t.inp), 0);
        for (int c = 0; c < 2; c++) {
            PintarCelda(entrada_[c], ent_prev_[c] == 0xFF ? 0 : ent_prev_[c], t.inp);
            PintarCelda(salida_[c], sal_prev_[c] == 0xFF ? 0 : sal_prev_[c], t.on);
            lv_obj_set_style_text_color(letra_ent_[c], lv_color_hex(t.inp), 0);
            lv_obj_set_style_text_color(letra_sal_[c], lv_color_hex(t.on), 0);
        }
    }

    void ActualizarVariables(const PanelDatos& d) {
        const TemaPanel& t = kTemasPanel[tema_];
        char buf[16];
        struct { bool ok; float v; float escala; float limite; const char* fmt; uint32_t col; } m[4] = {
            {d.total_ok, d.total_a, VAR_ESCALA_TOTAL_A, LIMITE_CORRIENTE_TOTAL_A, "%.2f", t.total},
            {d.total_ok, d.vbus_v, VAR_ESCALA_VBUS_V, 0, "%.1f", t.volt},
            {d.punto_ok, d.punto_a, VAR_ESCALA_PUNTO_A, LIMITE_CORRIENTE_C0_A, "%.2f", t.punto},
            {d.temp_ok, d.temp_c, VAR_ESCALA_TEMP_C, LIMITE_TEMPERATURA_C, "%.0f\xC2\xB0", t.temp},
        };
        for (int i = 0; i < 4; i++) {
            if (m[i].ok) snprintf(buf, sizeof(buf), m[i].fmt, m[i].v);
            else snprintf(buf, sizeof(buf), "--");
            lv_label_set_text(valores_[i], buf);
            float frac = m[i].ok ? m[i].v / m[i].escala : 0;
            if (frac < 0) frac = -frac;
            if (frac > 1) frac = 1;
            lv_arc_set_value(arcos_[i], (int32_t)(frac * 1000));
            bool alerta = m[i].ok && m[i].limite > 0 && m[i].v >= m[i].limite * VAR_ALERTA_FRACCION;
            uint32_t c = alerta ? PANEL_COLOR_ALERTA : m[i].col;
            lv_obj_set_style_arc_color(arcos_[i], lv_color_hex(c), LV_PART_INDICATOR);
            lv_obj_set_style_text_color(valores_[i], lv_color_hex(c), 0);
        }
        if (d.modo != modo_) {
            modo_ = d.modo;
            PintarModo(modo_);
        }
    }

    void ActualizarEscritura(const PanelDatos& d) {
        const TemaPanel& t = kTemasPanel[tema_];
        for (int c = 0; c < 2; c++) {
            if (d.entrada[c] != ent_prev_[c]) {
                ent_prev_[c] = d.entrada[c];
                PintarCelda(entrada_[c], d.entrada[c], t.inp);
            }
            if (d.salida[c] != sal_prev_[c]) {
                sal_prev_[c] = d.salida[c];
                PintarCelda(salida_[c], d.salida[c], t.on);
            }
            lv_label_set_text(letra_ent_[c], d.letra_entrada[c].empty() ? "\xC2\xB7" : d.letra_entrada[c].c_str());
            lv_label_set_text(letra_sal_[c], d.letra_salida[c].empty() ? "\xC2\xB7" : d.letra_salida[c].c_str());
            lv_obj_set_style_text_color(letra_ent_[c], lv_color_hex(d.letra_entrada[c].empty() ? t.off : t.inp), 0);
            lv_obj_set_style_text_color(letra_sal_[c], lv_color_hex(d.letra_salida[c].empty() ? t.off : t.on), 0);
        }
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
        ConstruirVariables();
        ConstruirEscritura();
        AplicarTema();
    }

    int Pantalla() const { return pantalla_; }
    bool PanelVisible() const { return pantalla_ != kPantallaNinguna; }

    void SetPantalla(int p) {
        if (var_ == nullptr) return;
        DisplayLockGuard lock(this);
        pantalla_ = p;
        lv_obj_add_flag(var_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(esc_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t* o = (p == kPantallaVariables) ? var_ : (p == kPantallaEscritura ? esc_ : nullptr);
        if (o) {
            lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(o);
        }
    }

    // Acepta "oceano", "terminal", "lavanda". Devuelve false si no existe.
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
        if (var_ == nullptr || i < 0 || i >= kNumTemasPanel) return;
        {
            DisplayLockGuard lock(this);
            tema_ = i;
            AplicarTema();
        }
        Settings settings("braille", true);
        settings.SetInt("tema", i);
    }

    void Actualizar(const PanelDatos& d) {
        if (var_ == nullptr) return;
        DisplayLockGuard lock(this);
        if (pantalla_ == kPantallaVariables) ActualizarVariables(d);
        else if (pantalla_ == kPantallaEscritura) ActualizarEscritura(d);
    }
};

#endif // _BRAILLE_DISPLAY_H_
