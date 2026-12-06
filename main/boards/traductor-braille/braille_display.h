// Pantalla del traductor Braille (128x160): interfaz de XiaoZhi con un rostro
// propio para FryIA, pantalla de arranque y tres pantallas, con 3 temas de
// color (oceano, terminal, lavanda):
//  - Variables: 4 indicadores de arco (corriente total, voltaje del bus,
//    corriente de un punto y temperatura).
//  - Escritura: palabra en curso arriba, celdas de las teclas en espejo y
//    celdas de lectura, con el numero de cada punto y el caracter debajo.
//  - Lectura: frase recibida arriba, las dos celdas de lectura grandes, el
//    avance de la frase y la velocidad de deletreo.

#ifndef _BRAILLE_DISPLAY_H_
#define _BRAILLE_DISPLAY_H_

#include "display/lcd_display.h"
#include "lvgl_theme.h"
#include "settings.h"
#include "config.h"
#include <material_symbols.h>
#include <string>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <atomic>
#include <esp_heap_caps.h>

enum PantallaBraille { kPantallaNinguna = 0, kPantallaVariables = 1, kPantallaEscritura = 2, kPantallaLectura = 3 };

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
    std::string palabra;           // Escritura: palabra que se esta escribiendo
    float espera[2] = {-1, -1};    // Escritura: avance de la confirmacion de cada celda (0..1, -1 = nada)
    // Lectura
    std::string frase;
    int paso = 0;                  // caracter actual (1..total), 0 = sin frase
    int total = 0;
    float seg_letra = 1.5f;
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

// Patrones del arranque: f r y i a (bit 0 = punto 1)
static const uint8_t kArranquePatrones[5] = {0x0B, 0x17, 0x3D, 0x0A, 0x01};
static const char* const kArranqueLetras[5] = {"f", "r", "y", "i", "a"};
#define ARRANQUE_PASO_MS     700
#define ARRANQUE_PAGINA1_MS  3000
#define ARRANQUE_TOTAL_MS    6500

class BrailleDisplay : public SpiLcdDisplay {
private:
    struct Punto { lv_obj_t* circulo; lv_obj_t* numero; };
    struct Celda { lv_obj_t* caja; Punto puntos[6]; };

    int pantalla_ = kPantallaNinguna;
    int tema_ = 0;

    // Espejo de la pantalla para la pagina web (RGB565, mismo contenido que el TFT)
    uint16_t* espejo_ = nullptr;
    std::mutex espejo_mutex_;
    std::atomic<bool> espejo_cambio_{false};
    bool espejo_swap_ = false;

    // LVGL avisa antes de enviar cada franja al TFT: se copia al espejo
    static void EspejoFlush(lv_event_t* e) {
        auto* self = static_cast<BrailleDisplay*>(lv_event_get_user_data(e));
        auto* disp = static_cast<lv_display_t*>(lv_event_get_target(e));
        auto* a = static_cast<const lv_area_t*>(lv_event_get_param(e));
        lv_draw_buf_t* buf = lv_display_get_buf_active(disp);
        if (self->espejo_ == nullptr || a == nullptr || buf == nullptr || buf->data == nullptr) return;
        int w = a->x2 - a->x1 + 1;
        uint32_t stride = buf->header.stride ? buf->header.stride : (uint32_t)w * 2;
        std::lock_guard<std::mutex> lock(self->espejo_mutex_);
        for (int y = a->y1; y <= a->y2; y++) {
            if (y < 0 || y >= DISPLAY_HEIGHT) continue;
            const uint8_t* src = buf->data + (size_t)(y - a->y1) * stride;
            for (int x = a->x1; x <= a->x2; x++) {
                if (x < 0 || x >= DISPLAY_WIDTH) continue;
                const uint8_t* px = src + (x - a->x1) * 2;
                uint16_t c = (uint16_t)px[0] | ((uint16_t)px[1] << 8);
                if (self->espejo_swap_) c = (uint16_t)((c >> 8) | (c << 8));
                self->espejo_[y * DISPLAY_WIDTH + x] = c;
            }
        }
        self->espejo_cambio_ = true;
    }

    void IniciarEspejo() {
        espejo_ = static_cast<uint16_t*>(heap_caps_calloc(DISPLAY_WIDTH * DISPLAY_HEIGHT, 2,
                                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (espejo_ == nullptr || display_ == nullptr) return;
        espejo_swap_ = lv_display_get_color_format(display_) == LV_COLOR_FORMAT_RGB565_SWAPPED;
        lv_display_add_event_cb(display_, EspejoFlush, LV_EVENT_FLUSH_START, this);
        lv_obj_invalidate(lv_screen_active());   // primer cuadro completo
    }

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
    lv_obj_t* lapiz_ = nullptr;
    lv_obj_t* palabra_ = nullptr;
    lv_obj_t* flecha_esc_ = nullptr;
    lv_obj_t* flecha_lec_ = nullptr;
    Celda entrada_[2];               // [0] = celda 1 (derecha), [1] = celda 2 (izquierda)
    Celda salida_[2];                // [0] = celda 1 (izquierda), [1] = celda 2 (derecha)
    lv_obj_t* letra_ent_[2] = {};
    lv_obj_t* letra_sal_[2] = {};
    lv_obj_t* barra_[2] = {};        // avance de la confirmacion de cada celda
    lv_obj_t* barra_fill_[2] = {};
    uint8_t ent_prev_[2] = {0xFF, 0xFF};
    uint8_t sal_prev_[2] = {0xFF, 0xFF};

    // Lectura
    lv_obj_t* lec_ = nullptr;
    lv_obj_t* libro_[2] = {};
    lv_obj_t* frase_ = nullptr;
    lv_obj_t* info_ = nullptr;
    Celda lectura_[2];
    lv_obj_t* letra_lec_[2] = {};
    lv_obj_t* avance_ = nullptr;
    lv_obj_t* avance_fill_ = nullptr;
    lv_obj_t* reloj_ = nullptr;
    lv_obj_t* velocidad_ = nullptr;
    uint8_t lec_prev_[2] = {0xFF, 0xFF};
    std::string frase_prev_;

    // Arranque
    lv_obj_t* arranque_ = nullptr;
    lv_obj_t* arr_pag1_ = nullptr;
    lv_obj_t* arr_pag2_ = nullptr;
    Celda arr_celdas_[2];
    lv_obj_t* arr_letras_[2] = {};
    lv_obj_t* arr_barra_ = nullptr;
    lv_timer_t* arr_timer_ = nullptr;
    uint32_t arr_inicio_ = 0;

    // Rostro de FryIA
    lv_obj_t* visor_ = nullptr;
    lv_obj_t* ojos_[2] = {};
    lv_obj_t* brillos_[2] = {};
    lv_obj_t* boca_[5] = {};
    lv_obj_t* boca_o_ = nullptr;
    lv_timer_t* parpadeo_ = nullptr;
    int expresion_ = 0;
    int ticks_ = 0;

    // ---------- Utilidades ----------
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

    static lv_obj_t* Texto(lv_obj_t* parent, int x, int y, const lv_font_t* font, int ancho = 0,
                           lv_text_align_t alin = LV_TEXT_ALIGN_CENTER) {
        lv_obj_t* l = lv_label_create(parent);
        lv_obj_set_pos(l, x, y);
        if (font) lv_obj_set_style_text_font(l, font, 0);
        if (ancho > 0) {
            lv_obj_set_width(l, ancho);
            lv_obj_set_style_text_align(l, alin, 0);
        }
        lv_label_set_text(l, "");
        return l;
    }

    const lv_font_t* IconFont() {
        auto t = static_cast<LvglTheme*>(current_theme_);
        return (t && t->icon_font()) ? t->icon_font()->font() : nullptr;
    }

    // espejo = true: punto 1 arriba a la derecha (como se escribe)
    void CrearCelda(Celda& c, lv_obj_t* parent, int x, int y, bool espejo,
                    int sz, int gx, int pitch, bool numeros) {
        c.caja = Caja(parent, x, y, sz * 2 + gx + 8, sz + pitch * 2 + 4, 7);
        for (int d = 0; d < 6; d++) {
            bool izquierda = (d < 3) ? !espejo : espejo;
            int px = x + (izquierda ? 4 : 4 + sz + gx);
            int py = y + 2 + (d % 3) * pitch;
            lv_obj_t* circ = Caja(parent, px, py, sz, sz, LV_RADIUS_CIRCLE);
            lv_obj_set_style_border_width(circ, 1, 0);
            lv_obj_add_flag(circ, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
            lv_obj_t* num = nullptr;
            if (numeros) {
                num = lv_label_create(circ);
                char t[2] = {(char)('1' + d), 0};
                lv_label_set_text(num, t);
                lv_obj_center(num);
            }
            c.puntos[d] = {circ, num};
        }
    }

    static lv_obj_t* Barra(lv_obj_t* parent, int x, int y, int w, int h, lv_obj_t** fill) {
        lv_obj_t* b = Caja(parent, x, y, w, h, h / 2 + 1);
        *fill = Caja(b, 0, 0, 0, h, h / 2 + 1);
        return b;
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
    void ConstruirEscritura() {
        const lv_font_t* icon = IconFont();
        esc_ = Caja(lv_screen_active(), 0, 0, LV_HOR_RES, LV_VER_RES, 0);

        lapiz_ = Texto(esc_, 2, 0, icon);
        lv_label_set_text(lapiz_, MATERIAL_SYMBOLS_EDIT_SQUARE);
        palabra_ = Texto(esc_, 21, -2, nullptr, 105, LV_TEXT_ALIGN_LEFT);
        lv_label_set_long_mode(palabra_, LV_LABEL_LONG_CLIP);

        flecha_esc_ = Texto(esc_, 0, 34, icon);
        lv_label_set_text(flecha_esc_, MATERIAL_SYMBOLS_ARROW_BACK);
        // Teclas en espejo: celda 1 a la derecha, celda 2 a la izquierda
        CrearCelda(entrada_[0], esc_, 68, 18, true, 15, 5, 16, true);
        CrearCelda(entrada_[1], esc_, 17, 18, true, 15, 5, 16, true);
        letra_ent_[0] = Texto(esc_, 89 - 20, 66, nullptr, 40);
        letra_ent_[1] = Texto(esc_, 38 - 20, 66, nullptr, 40);
        barra_[0] = Barra(esc_, 68, 85, 43, 2, &barra_fill_[0]);
        barra_[1] = Barra(esc_, 17, 85, 43, 2, &barra_fill_[1]);

        flecha_lec_ = Texto(esc_, 0, 105, icon);
        lv_label_set_text(flecha_lec_, MATERIAL_SYMBOLS_ARROW_FORWARD);
        // Lectura: celda 1 a la izquierda, celda 2 a la derecha
        CrearCelda(salida_[0], esc_, 17, 89, false, 15, 5, 16, true);
        CrearCelda(salida_[1], esc_, 68, 89, false, 15, 5, 16, true);
        letra_sal_[0] = Texto(esc_, 38 - 20, 137, nullptr, 40);
        letra_sal_[1] = Texto(esc_, 89 - 20, 137, nullptr, 40);

        lv_obj_add_flag(esc_, LV_OBJ_FLAG_HIDDEN);
    }

    // ---------- Construccion: Lectura ----------
    void ConstruirLectura() {
        const lv_font_t* icon = IconFont();
        lec_ = Caja(lv_screen_active(), 0, 0, LV_HOR_RES, LV_VER_RES, 0);

        // Librito: dos paginas
        for (int i = 0; i < 2; i++) {
            libro_[i] = Caja(lec_, 3 + i * 8, 4, 8, 12, 1);
            lv_obj_set_style_bg_opa(libro_[i], LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(libro_[i], 1, 0);
        }
        frase_ = Texto(lec_, 23, -2, nullptr, 103, LV_TEXT_ALIGN_LEFT);
        lv_label_set_long_mode(frase_, LV_LABEL_LONG_SCROLL_CIRCULAR);
        info_ = Texto(lec_, 4, 17, nullptr, 120, LV_TEXT_ALIGN_LEFT);

        CrearCelda(lectura_[0], lec_, 11, 40, false, 17, 7, 19, true);
        CrearCelda(lectura_[1], lec_, 67, 40, false, 17, 7, 19, true);
        letra_lec_[0] = Texto(lec_, 35 - 20, 102, nullptr, 40);
        letra_lec_[1] = Texto(lec_, 91 - 20, 102, nullptr, 40);

        avance_ = Barra(lec_, 4, 127, 120, 3, &avance_fill_);
        reloj_ = Texto(lec_, 2, 137, icon);
        lv_label_set_text(reloj_, MATERIAL_SYMBOLS_SCHEDULE);
        velocidad_ = Texto(lec_, 22, 136, nullptr, 104, LV_TEXT_ALIGN_LEFT);

        lv_obj_add_flag(lec_, LV_OBJ_FLAG_HIDDEN);
    }

    // ---------- Construccion: Arranque ----------
    void ConstruirArranque() {
        arranque_ = Caja(lv_layer_top(), 0, 0, LV_HOR_RES, LV_VER_RES, 0);
        arr_pag1_ = Caja(arranque_, 0, 0, LV_HOR_RES, LV_VER_RES, 0);
        lv_obj_set_style_bg_opa(arr_pag1_, LV_OPA_TRANSP, 0);
        lv_obj_t* titulo = Texto(arr_pag1_, 0, 4, nullptr, LV_HOR_RES);
        lv_label_set_text(titulo, "FryIA");
        CrearCelda(arr_celdas_[0], arr_pag1_, 13, 30, false, 14, 6, 17, false);
        CrearCelda(arr_celdas_[1], arr_pag1_, 67, 30, false, 14, 6, 17, false);
        arr_letras_[0] = Texto(arr_pag1_, 34 - 20, 86, nullptr, 40);
        arr_letras_[1] = Texto(arr_pag1_, 88 - 20, 86, nullptr, 40);
        lv_obj_t* l1 = Texto(arr_pag1_, 0, 110, nullptr, LV_HOR_RES);
        lv_label_set_text(l1, "Traductor");
        lv_obj_t* l2 = Texto(arr_pag1_, 0, 128, nullptr, LV_HOR_RES);
        lv_label_set_text(l2, "Braille");

        arr_pag2_ = Caja(arranque_, 0, 0, LV_HOR_RES, LV_VER_RES, 0);
        lv_obj_set_style_bg_opa(arr_pag2_, LV_OPA_TRANSP, 0);
        lv_obj_t* t2 = Texto(arr_pag2_, 0, 1, nullptr, LV_HOR_RES);
        lv_label_set_text(t2, "Bot\xC3\xB3n BOOT");
        static const char* const filas[5][2] = {
            {"1x", "Hablar"}, {"2x", "Variables"}, {"3x", "Escritura"},
            {"4x", "Lectura"}, {"Largo", "Tema"}};
        for (int i = 0; i < 5; i++) {
            lv_obj_t* a = Texto(arr_pag2_, 6, 26 + i * 23, nullptr);
            lv_label_set_text(a, filas[i][0]);
            lv_obj_t* b = Texto(arr_pag2_, 54, 26 + i * 23, nullptr);
            lv_label_set_text(b, filas[i][1]);
        }
        lv_obj_add_flag(arr_pag2_, LV_OBJ_FLAG_HIDDEN);

        arr_barra_ = Barra(arranque_, 44, 151, 40, 3, &arr_barra_fill_);
        arr_inicio_ = lv_tick_get();
        arr_timer_ = lv_timer_create([](lv_timer_t* t) {
            static_cast<BrailleDisplay*>(lv_timer_get_user_data(t))->PasoArranque();
        }, 100, this);
    }
    lv_obj_t* arr_barra_fill_ = nullptr;
    int arr_paso_ = -1;

    // Se ejecuta dentro de la tarea de LVGL (con el bloqueo ya tomado)
    void PasoArranque() {
        uint32_t t = lv_tick_elaps(arr_inicio_);
        if (t >= ARRANQUE_TOTAL_MS) {
            lv_timer_delete(arr_timer_);
            arr_timer_ = nullptr;
            lv_obj_delete(arranque_);
            arranque_ = nullptr;
            return;
        }
        lv_obj_set_width(arr_barra_fill_, (int32_t)(40 * t / ARRANQUE_TOTAL_MS));
        if (t >= ARRANQUE_PAGINA1_MS) {
            lv_obj_add_flag(arr_pag1_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(arr_pag2_, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        int paso = (t / ARRANQUE_PASO_MS) % 3;   // (f r) (y i) (a)
        if (paso == arr_paso_) return;
        arr_paso_ = paso;
        const TemaPanel& tm = kTemasPanel[tema_];
        for (int c = 0; c < 2; c++) {
            int i = paso * 2 + c;
            bool hay = i < 5;
            PintarCelda(arr_celdas_[c], hay ? kArranquePatrones[i] : 0, tm.on);
            lv_label_set_text(arr_letras_[c], hay ? kArranqueLetras[i] : "");
        }
    }

    // ---------- Construccion: Rostro ----------
    void ConstruirRostro() {
        if (emoji_box_ != nullptr) lv_obj_add_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
        visor_ = Caja(lv_screen_active(), 0, 0, 88, 58, 16);
        lv_obj_align(visor_, LV_ALIGN_CENTER, 0, -6);
        lv_obj_set_style_shadow_width(visor_, 6, 0);
        lv_obj_set_style_shadow_opa(visor_, LV_OPA_30, 0);
        for (int i = 0; i < 2; i++) {
            ojos_[i] = Caja(visor_, 0, 0, 16, 16, LV_RADIUS_CIRCLE);
            brillos_[i] = Caja(ojos_[i], 3, 3, 5, 5, LV_RADIUS_CIRCLE);
            lv_obj_set_style_bg_color(brillos_[i], lv_color_white(), 0);
            lv_obj_set_style_bg_opa(brillos_[i], LV_OPA_80, 0);
        }
        for (int i = 0; i < 5; i++) boca_[i] = Caja(visor_, 0, 0, 5, 5, LV_RADIUS_CIRCLE);
        boca_o_ = Caja(visor_, 38, 36, 12, 12, LV_RADIUS_CIRCLE);
        lv_obj_set_style_bg_opa(boca_o_, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(boca_o_, 2, 0);
        parpadeo_ = lv_timer_create([](lv_timer_t* t) {
            static_cast<BrailleDisplay*>(lv_timer_get_user_data(t))->TickRostro();
        }, 150, this);
        DibujarRostro(false);
    }

    enum Expresion { kNeutral = 0, kFeliz, kTriste, kSorpresa, kPensando, kDormido };

    static int ExpresionDe(const char* e) {
        static const char* const feliz[] = {"happy", "laughing", "funny", "loving", "relaxed", "delicious",
                                            "kissy", "confident", "winking", "cool", "silly"};
        static const char* const triste[] = {"sad", "crying", "angry", "embarrassed"};
        if (e == nullptr) return kNeutral;
        for (auto f : feliz) if (strcmp(e, f) == 0) return kFeliz;
        for (auto f : triste) if (strcmp(e, f) == 0) return kTriste;
        if (!strcmp(e, "surprised") || !strcmp(e, "shocked")) return kSorpresa;
        if (!strcmp(e, "thinking") || !strcmp(e, "confused")) return kPensando;
        if (!strcmp(e, "sleepy")) return kDormido;
        return kNeutral;
    }

    // cerrar = parpadeo
    void DibujarRostro(bool cerrar) {
        if (visor_ == nullptr) return;
        static const int8_t bocas[6][5] = {
            {0, 0, 0, 0, 0}, {-3, 1, 2, 1, -3}, {3, 0, -1, 0, 3},
            {0, 0, 0, 0, 0}, {0, 0, 0, 0, 0}, {0, 0, 0, 0, 0}};
        int dx = 0, dy = 0;
        if (expresion_ == kTriste) dy = 2;
        if (expresion_ == kSorpresa) dy = -1;
        if (expresion_ == kPensando) { dx = 3; dy = -3; }
        bool cerrados = cerrar || expresion_ == kDormido;
        for (int i = 0; i < 2; i++) {
            int cx = (i ? 62 : 26) + dx, cy = 20 + dy;
            if (cerrados) {
                lv_obj_set_size(ojos_[i], 16, 3);
                lv_obj_set_pos(ojos_[i], cx - 8, cy - 1);
                lv_obj_add_flag(brillos_[i], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_set_size(ojos_[i], 16, 16);
                lv_obj_set_pos(ojos_[i], cx - 8, cy - 8);
                lv_obj_remove_flag(brillos_[i], LV_OBJ_FLAG_HIDDEN);
            }
        }
        bool o = expresion_ == kSorpresa;
        bool corta = expresion_ == kPensando || expresion_ == kDormido;
        for (int i = 0; i < 5; i++) {
            bool ver = !o && !(corta && (i == 0 || i == 4));
            if (ver) {
                lv_obj_remove_flag(boca_[i], LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_pos(boca_[i], 26 + i * 8, 40 + bocas[expresion_][i]);
            } else {
                lv_obj_add_flag(boca_[i], LV_OBJ_FLAG_HIDDEN);
            }
        }
        if (o) lv_obj_remove_flag(boca_o_, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(boca_o_, LV_OBJ_FLAG_HIDDEN);
    }

    // Parpadeo cada ~4 s (27 ticks de 150 ms)
    void TickRostro() {
        ticks_ = (ticks_ + 1) % 27;
        if (ticks_ == 0) DibujarRostro(true);
        else if (ticks_ == 1) DibujarRostro(false);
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
            if (p.numero) lv_obj_set_style_text_color(p.numero, lv_color_hex(t.bg), 0);
        } else {
            lv_obj_set_style_bg_opa(p.circulo, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_color(p.circulo, lv_color_hex(t.off), 0);
            lv_obj_set_style_shadow_width(p.circulo, 0, 0);
            if (p.numero) lv_obj_set_style_text_color(p.numero, lv_color_hex(t.mute), 0);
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

    static void ColorTexto(lv_obj_t* o, uint32_t c) { lv_obj_set_style_text_color(o, lv_color_hex(c), 0); }

    void AplicarTema() {
        const TemaPanel& t = kTemasPanel[tema_];
        // Variables
        lv_obj_set_style_bg_color(var_, lv_color_hex(t.bg), 0);
        const uint32_t col[4] = {t.total, t.volt, t.punto, t.temp};
        for (int i = 0; i < 4; i++) {
            lv_obj_set_style_arc_color(arcos_[i], lv_color_hex(t.line), LV_PART_MAIN);
            lv_obj_set_style_arc_color(arcos_[i], lv_color_hex(col[i]), LV_PART_INDICATOR);
            ColorTexto(valores_[i], col[i]);
            ColorTexto(nombres_[i], t.mute);
        }
        lv_obj_set_style_line_color(rayo_, lv_color_hex(t.total), 0);
        ColorTexto(icono_volt_, t.volt);
        lv_obj_set_style_border_color(punto_anillo_, lv_color_hex(t.punto), 0);
        lv_obj_set_style_bg_color(punto_centro_, lv_color_hex(t.punto), 0);
        ColorTexto(icono_temp_, t.temp);
        PintarModo(modo_);
        // Escritura
        lv_obj_set_style_bg_color(esc_, lv_color_hex(t.bg), 0);
        ColorTexto(lapiz_, t.inp);
        ColorTexto(palabra_, t.on);
        ColorTexto(flecha_esc_, t.mute);
        ColorTexto(flecha_lec_, t.mute);
        for (int c = 0; c < 2; c++) {
            PintarCelda(entrada_[c], ent_prev_[c] == 0xFF ? 0 : ent_prev_[c], t.inp);
            PintarCelda(salida_[c], sal_prev_[c] == 0xFF ? 0 : sal_prev_[c], t.on);
            lv_obj_set_style_bg_color(barra_[c], lv_color_hex(t.line), 0);
            lv_obj_set_style_bg_color(barra_fill_[c], lv_color_hex(t.inp), 0);
        }
        // Lectura
        lv_obj_set_style_bg_color(lec_, lv_color_hex(t.bg), 0);
        for (auto b : libro_) lv_obj_set_style_border_color(b, lv_color_hex(t.on), 0);
        ColorTexto(frase_, t.on);
        ColorTexto(info_, t.mute);
        ColorTexto(reloj_, t.mute);
        ColorTexto(velocidad_, t.mute);
        lv_obj_set_style_bg_color(avance_, lv_color_hex(t.line), 0);
        lv_obj_set_style_bg_color(avance_fill_, lv_color_hex(t.on), 0);
        for (int c = 0; c < 2; c++) {
            PintarCelda(lectura_[c], lec_prev_[c] == 0xFF ? 0 : lec_prev_[c], t.on);
            ColorTexto(letra_lec_[c], t.on);
        }
        // Arranque
        if (arranque_ != nullptr) {
            lv_obj_set_style_bg_color(arranque_, lv_color_hex(t.bg), 0);
            lv_obj_set_style_text_color(arranque_, lv_color_hex(t.mute), 0);
            for (int c = 0; c < 2; c++) {
                PintarCelda(arr_celdas_[c], 0, t.on);
                ColorTexto(arr_letras_[c], t.on);
            }
            lv_obj_t* titulo = lv_obj_get_child(arr_pag1_, 0);
            if (titulo) ColorTexto(titulo, t.on);
            lv_obj_t* t2 = lv_obj_get_child(arr_pag2_, 0);
            if (t2) ColorTexto(t2, t.on);
            for (int i = 0; i < 5; i++) {
                lv_obj_t* a = lv_obj_get_child(arr_pag2_, 1 + i * 2);
                if (a) ColorTexto(a, t.inp);
            }
            lv_obj_set_style_bg_color(arr_barra_, lv_color_hex(t.line), 0);
            lv_obj_set_style_bg_color(arr_barra_fill_, lv_color_hex(t.on), 0);
            arr_paso_ = -1;
        }
        // Rostro
        if (visor_ != nullptr) {
            lv_obj_set_style_bg_color(visor_, lv_color_hex(t.bg), 0);
            for (int i = 0; i < 2; i++) {
                lv_obj_set_style_bg_color(ojos_[i], lv_color_hex(t.on), 0);
                lv_obj_set_style_shadow_width(ojos_[i], t.brillo ? 8 : 0, 0);
                lv_obj_set_style_shadow_color(ojos_[i], lv_color_hex(t.on), 0);
                lv_obj_set_style_shadow_opa(ojos_[i], LV_OPA_60, 0);
            }
            for (auto b : boca_) lv_obj_set_style_bg_color(b, lv_color_hex(t.on), 0);
            lv_obj_set_style_border_color(boca_o_, lv_color_hex(t.on), 0);
        }
    }

    // ---------- Actualizacion ----------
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
            ColorTexto(valores_[i], c);
        }
        if (d.modo != modo_) {
            modo_ = d.modo;
            PintarModo(modo_);
        }
    }

    void Letra(lv_obj_t* l, const std::string& s, uint32_t color) {
        const TemaPanel& t = kTemasPanel[tema_];
        lv_label_set_text(l, s.empty() ? "\xC2\xB7" : s.c_str());
        ColorTexto(l, s.empty() ? t.off : color);
    }

    void ActualizarEscritura(const PanelDatos& d) {
        const TemaPanel& t = kTemasPanel[tema_];
        lv_label_set_text(palabra_, (d.palabra + "_").c_str());
        for (int c = 0; c < 2; c++) {
            if (d.entrada[c] != ent_prev_[c]) {
                ent_prev_[c] = d.entrada[c];
                PintarCelda(entrada_[c], d.entrada[c], t.inp);
            }
            if (d.salida[c] != sal_prev_[c]) {
                sal_prev_[c] = d.salida[c];
                PintarCelda(salida_[c], d.salida[c], t.on);
            }
            Letra(letra_ent_[c], d.letra_entrada[c], t.inp);
            Letra(letra_sal_[c], d.letra_salida[c], t.on);
            float e = d.espera[c];
            lv_obj_set_width(barra_fill_[c], e < 0 ? 0 : (int32_t)(43 * (e > 1 ? 1 : e)));
        }
    }

    void ActualizarLectura(const PanelDatos& d) {
        const TemaPanel& t = kTemasPanel[tema_];
        if (d.frase != frase_prev_) {
            frase_prev_ = d.frase;
            lv_label_set_text(frase_, d.frase.empty() ? "Esperando..." : d.frase.c_str());
        }
        char buf[40];
        if (d.total > 0 && d.paso > 0) snprintf(buf, sizeof(buf), "paso %d de %d", d.paso, d.total);
        else if (d.total > 0) snprintf(buf, sizeof(buf), "listo");
        else snprintf(buf, sizeof(buf), "habla para leer");
        lv_label_set_text(info_, buf);
        for (int c = 0; c < 2; c++) {
            if (d.salida[c] != lec_prev_[c]) {
                lec_prev_[c] = d.salida[c];
                PintarCelda(lectura_[c], d.salida[c], t.on);
            }
            Letra(letra_lec_[c], d.letra_salida[c], t.on);
        }
        float frac = d.total > 0 ? (float)d.paso / d.total : 0;
        lv_obj_set_width(avance_fill_, (int32_t)(120 * (frac > 1 ? 1 : frac)));
        snprintf(buf, sizeof(buf), "%.1f s por paso", d.seg_letra);
        lv_label_set_text(velocidad_, buf);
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
        ConstruirRostro();
        ConstruirVariables();
        ConstruirEscritura();
        ConstruirLectura();
        ConstruirArranque();
        AplicarTema();
        IniciarEspejo();
    }

    // Copia comprimida de la pantalla (RLE) para enviarla por MQTT.
    // Formato: 'F' 'B' 1, ancho (2 bytes), alto (2 bytes), y luego rachas de
    // [cantidad 1..255][color RGB565, 2 bytes little endian].
    // Devuelve false si la pantalla no cambio desde la ultima copia (salvo forzar).
    bool CopiaPantalla(std::string& out, bool forzar) {
        if (espejo_ == nullptr) return false;
        if (!espejo_cambio_.exchange(false) && !forzar) return false;
        const int n = DISPLAY_WIDTH * DISPLAY_HEIGHT;
        out.clear();
        out.reserve(8192);
        out.push_back('F'); out.push_back('B'); out.push_back(1);
        out.push_back(DISPLAY_WIDTH & 0xFF); out.push_back(DISPLAY_WIDTH >> 8);
        out.push_back(DISPLAY_HEIGHT & 0xFF); out.push_back(DISPLAY_HEIGHT >> 8);
        std::lock_guard<std::mutex> lock(espejo_mutex_);
        int i = 0;
        while (i < n) {
            uint16_t c = espejo_[i];
            int k = 1;
            while (i + k < n && k < 255 && espejo_[i + k] == c) k++;
            out.push_back((char)k);
            out.push_back((char)(c & 0xFF));
            out.push_back((char)(c >> 8));
            i += k;
        }
        return true;
    }

    // Rostro propio en lugar de los emojis de XiaoZhi
    bool SetEmotion(const char* emotion) override {
        if (visor_ == nullptr) return SpiLcdDisplay::SetEmotion(emotion);
        DisplayLockGuard lock(this);
        expresion_ = ExpresionDe(emotion);
        DibujarRostro(false);
        return true;
    }

    int Pantalla() const { return pantalla_; }
    bool PanelVisible() const { return pantalla_ != kPantallaNinguna; }

    void SetPantalla(int p) {
        if (var_ == nullptr) return;
        DisplayLockGuard lock(this);
        pantalla_ = p;
        lv_obj_t* todas[3] = {var_, esc_, lec_};
        for (auto o : todas) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t* o = p == kPantallaVariables ? var_ : p == kPantallaEscritura ? esc_
                    : p == kPantallaLectura ? lec_ : nullptr;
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
        else if (pantalla_ == kPantallaLectura) ActualizarLectura(d);
    }
};

#endif // _BRAILLE_DISPLAY_H_
