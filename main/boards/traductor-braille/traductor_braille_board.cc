// Traductor Braille FryIA - placa propia basada en bread-compact-wifi-lcd.
// Etapa 1: pantalla, audio, bus I2C con escaneo, MAX6675 y teclado por 74HC4067.
// Etapa 2a: sensado de corriente con INA226 e INA219 (current_monitor.h).
// Panel de sensores en pantalla: doble clic en BOOT o por voz (braille_display.h).
// Temas del panel: oceano, terminal, lavanda (pulsacion larga en BOOT o por voz).
// Etapa 2b: salidas a solenoides por PCA9685 (~1526 Hz, 90 %), Modo Escritura
// (cada pulsador DIn activa la salida C(n-1)), pruebas y protecciones.
// Etapa 3: Modo Escritura con traduccion Braille letra a letra (braille_es.h):
// cada celda (teclas 1-6 y 7-12) es un caracter; se reconoce al soltar las teclas.
// Pantallas propias: Variables (doble clic) y Escritura (triple clic / modo escritura).
// Teclas de funcion opcionales en C12..C15 del multiplexor (TECLAS_FUNCION en config.h).
// Version 4: telemetria MQTT para la pagina web (variables, modo y copia de la pantalla).
// Version 3: Modo Lectura por silabas (las dos celdas a la vez).
// Version 2: tiempo de confirmacion en la escritura, Modo Lectura (voz -> Braille con
// deletreo), clics del boton BOOT contados por el firmware, arranque y rostro propios.

#include "wifi_board.h"
#include "codecs/no_audio_codec.h"
#include "display/lcd_display.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "mcp_server.h"
#include "led/single_led.h"
#include "current_monitor.h"
#include "braille_display.h"
#include "telemetria_mqtt.h"
#include "pca9685.h"
#include "braille_es.h"
#include "settings.h"

#include <esp_log.h>
#include <esp_rom_sys.h>
#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <driver/spi_common.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>

#include <string>
#include <vector>
#include <cstdio>
#include <mutex>
#include <atomic>
#include <cmath>

#define TAG "TraductorBraille"

class TraductorBrailleBoard : public WifiBoard {
private:
    Button boot_button_;
    BrailleDisplay* display_ = nullptr;
    i2c_master_bus_handle_t i2c_bus_ = nullptr;
    std::vector<uint8_t> i2c_found_;
    CurrentMonitor corriente_;
    TelemetriaMqtt telemetria_;

    // Lecturas en cache (las actualiza la tarea de sensores cada 500 ms)
    std::mutex hw_mutex_;          // protege el multiplexor y el MAX6675
    bool temp_ok_ = false;
    float temp_c_ = 0;
    bool teclas_[MUX_NUM_KEYS] = {};

    // Salidas y modos
    enum Modo { kModoNormal = 0, kModoEscritura = 1, kModoPrueba = 2, kModoFalla = 3, kModoLectura = 4 };
    Pca9685 pca_;
    std::atomic<int> modo_{kModoNormal};
    std::mutex modo_mutex_;
    std::string falla_motivo_;
    uint16_t prueba_mascara_ = 0;     // salidas de la prueba simple
    bool prueba_secuencia_ = false;   // recorrer C0..C11 uno por uno
    TickType_t prueba_inicio_ = 0;
    TickType_t prueba_fin_ = 0;

    // Modo Escritura: estado de cada celda y texto escrito
    TraductorBraille traductor_;
    uint8_t celda_acum_[2] = {};        // puntos oprimidos desde que se toco la celda
    bool celda_activa_[2] = {};
    uint8_t celda_mostrar_[2] = {};     // ultimo caracter reconocido en la celda
    TickType_t celda_hasta_[2] = {};
    std::string celda_letra_[2];        // caracter que muestra cada celda de lectura
    TickType_t celda_ultimo_[2] = {};   // ultima vez que se oprimio una tecla de la celda
    int espera_ms_ = ESCRITURA_ESPERA_MS;   // tiempo sin tocar la celda para confirmar el caracter

    // Modo Lectura
    std::mutex lectura_mutex_;
    std::vector<PasoBraille> lec_pasos_;
    std::string lec_frase_;
    TickType_t lec_t0_ = 0;
    bool lec_activa_ = false;           // hay una frase en curso
    int vel_ms_ = LECTURA_VELOCIDAD_MS; // tiempo por caracter

    // Boton BOOT
    volatile TickType_t boton_abajo_ = 0;
    volatile TickType_t ultimo_clic_ = 0;
    std::atomic<int> clics_{0};
    std::mutex texto_mutex_;
    std::string texto_;

    // ---------- Seguridad: solenoides apagados desde el arranque ----------
    void InitializeSafeOutputs() {
        gpio_set_level(PCA9685_OE_PIN, 1);
        gpio_config_t oe = {};
        oe.pin_bit_mask = 1ULL << PCA9685_OE_PIN;
        oe.mode = GPIO_MODE_OUTPUT;
        ESP_ERROR_CHECK(gpio_config(&oe));
        gpio_set_level(PCA9685_OE_PIN, 1);
    }

    // ---------- Pantalla ----------
    // El driver ST7789 no configura potencia, VCOM ni gamma del ST7735; sin esto
    // los negros salen grises y los colores lavados. Valores del ST7735R/S.
    void ConfigurarSt7735(esp_lcd_panel_io_handle_t io) {
        struct Cmd { uint8_t cmd; uint8_t data[16]; uint8_t len; };
        static const Cmd cmds[] = {
            {0xB1, {0x01, 0x2C, 0x2D}, 3},                         // FRMCTR1
            {0xB2, {0x01, 0x2C, 0x2D}, 3},                         // FRMCTR2
            {0xB3, {0x01, 0x2C, 0x2D, 0x01, 0x2C, 0x2D}, 6},       // FRMCTR3
            {0xB4, {0x07}, 1},                                     // INVCTR (inversion de linea)
            {0xC0, {0xA2, 0x02, 0x84}, 3},                         // PWCTR1
            {0xC1, {0xC5}, 1},                                     // PWCTR2
            {0xC2, {0x0A, 0x00}, 2},                               // PWCTR3
            {0xC3, {0x8A, 0x2A}, 2},                               // PWCTR4
            {0xC4, {0x8A, 0xEE}, 2},                               // PWCTR5
            {0xC5, {0x0E}, 1},                                     // VMCTR1 (VCOM)
            {0xE0, {0x02, 0x1C, 0x07, 0x12, 0x37, 0x32, 0x29, 0x2D,
                    0x29, 0x25, 0x2B, 0x39, 0x00, 0x01, 0x03, 0x10}, 16},  // gamma +
            {0xE1, {0x03, 0x1D, 0x07, 0x06, 0x2E, 0x2C, 0x29, 0x2D,
                    0x2E, 0x2E, 0x37, 0x3F, 0x00, 0x00, 0x02, 0x10}, 16},  // gamma -
            {0x13, {0}, 0},                                        // NORON
        };
        for (const auto& c : cmds) {
            esp_lcd_panel_io_tx_param(io, c.cmd, c.len ? c.data : nullptr, c.len);
        }
    }

    void InitializeSpi() {
        spi_bus_config_t buscfg = {};
        buscfg.mosi_io_num = DISPLAY_MOSI_PIN;
        buscfg.miso_io_num = GPIO_NUM_NC;
        buscfg.sclk_io_num = DISPLAY_CLK_PIN;
        buscfg.quadwp_io_num = GPIO_NUM_NC;
        buscfg.quadhd_io_num = GPIO_NUM_NC;
        buscfg.max_transfer_sz = DISPLAY_WIDTH * DISPLAY_HEIGHT * sizeof(uint16_t);
        ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &buscfg, SPI_DMA_CH_AUTO));
    }

    void InitializeLcdDisplay() {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;

        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.cs_gpio_num = DISPLAY_CS_PIN;
        io_config.dc_gpio_num = DISPLAY_DC_PIN;
        io_config.spi_mode = DISPLAY_SPI_MODE;
        io_config.pclk_hz = 40 * 1000 * 1000;
        io_config.trans_queue_depth = 10;
        io_config.lcd_cmd_bits = 8;
        io_config.lcd_param_bits = 8;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI3_HOST, &io_config, &panel_io));

        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = DISPLAY_RST_PIN;
        panel_config.rgb_ele_order = DISPLAY_RGB_ORDER;
        panel_config.bits_per_pixel = 16;
        // El ST7735 usa el mismo juego de comandos que el driver ST7789
        ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(panel_io, &panel_config, &panel));

        esp_lcd_panel_reset(panel);
        esp_lcd_panel_init(panel);
#if DISPLAY_ST7735_INIT
        ConfigurarSt7735(panel_io);
#endif
        esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR);
        esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
        esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);

        display_ = new BrailleDisplay(panel_io, panel,
            DISPLAY_WIDTH, DISPLAY_HEIGHT, DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y,
            DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY);
    }

    // Los clics se cuentan aqui y se interpretan en la tarea de E/S cuando termina la rafaga:
    // 1 = hablar, 2 = Variables, 3 = Modo Escritura, 4 = Modo Lectura.
    void InitializeButtons() {
        boot_button_.OnPressDown([this]() { boton_abajo_ = xTaskGetTickCount(); });
        boot_button_.OnPressUp([this]() {
            TickType_t ahora = xTaskGetTickCount();
            if (ahora - boton_abajo_ < pdMS_TO_TICKS(600)) {
                clics_++;
                ultimo_clic_ = ahora;
            }
        });
        // Pulsacion larga: cambiar de tema de color
        boot_button_.OnLongPress([this]() { display_->SiguienteTema(); });
    }

    void AccionClics(int n) {
        auto& app = Application::GetInstance();
        switch (n) {
            case 1:
                if (app.GetDeviceState() == kDeviceStateStarting) EnterWifiConfigMode();
                else app.ToggleChatState();
                break;
            case 2:
                if (display_->Pantalla() == kPantallaVariables) {
                    int m = modo_;
                    display_->SetPantalla(m == kModoEscritura ? kPantallaEscritura
                                          : m == kModoLectura ? kPantallaLectura : kPantallaNinguna);
                } else {
                    display_->SetPantalla(kPantallaVariables);
                }
                break;
            case 3:
                CambiarModo(modo_ == kModoEscritura ? kModoNormal : kModoEscritura);
                break;
            case 4:
                CambiarModo(modo_ == kModoLectura ? kModoNormal : kModoLectura);
                break;
            default:
                break;
        }
    }

    // ---------- Salidas: habilitar, apagar y fallas ----------
    void HabilitarSalidas(bool habilitar) {
        gpio_set_level(PCA9685_OE_PIN, habilitar ? 0 : 1);   // OE activo en bajo
    }

    void Falla(const std::string& motivo) {
        {
            std::lock_guard<std::mutex> lock(modo_mutex_);
            if (modo_ == kModoFalla) return;
            falla_motivo_ = motivo;
            modo_ = kModoFalla;
        }
        HabilitarSalidas(false);
        pca_.ApagarTodo();
        ESP_LOGE(TAG, "FALLA: %s. Salidas apagadas.", motivo.c_str());
    }

    // Cambia de modo apagando todo primero. Salir de una falla exige pedir un modo de nuevo.
    bool CambiarModo(int nuevo) {
        if (!pca_.Listo()) return false;
        std::lock_guard<std::mutex> lock(modo_mutex_);
        pca_.ApagarTodo();
        falla_motivo_.clear();
        if (nuevo == kModoLectura) {
            std::lock_guard<std::mutex> lk(lectura_mutex_);
            lec_activa_ = false;
            lec_pasos_.clear();
            lec_frase_.clear();
        }
        if (nuevo == kModoEscritura) {
            traductor_.Reiniciar();
            for (int c = 0; c < 2; c++) {
                celda_acum_[c] = 0;
                celda_activa_[c] = false;
                celda_mostrar_[c] = 0;
                celda_hasta_[c] = 0;
            }
        }
        modo_ = nuevo;
        HabilitarSalidas(true);
        return true;
    }

    void IniciarPrueba(uint16_t mascara, bool secuencia, int segundos) {
        std::lock_guard<std::mutex> lock(modo_mutex_);
        prueba_mascara_ = mascara;
        prueba_secuencia_ = secuencia;
        prueba_inicio_ = xTaskGetTickCount();
        prueba_fin_ = prueba_inicio_ + (secuencia
            ? pdMS_TO_TICKS(SECUENCIA_PASO_MS * 12)
            : pdMS_TO_TICKS(segundos * 1000));
    }

    // ---------- Tarea de entradas/salidas (cada IO_PERIODO_MS) ----------
    void LeerTeclasCrudas(bool out[MUX_NUM_KEYS]) {
        std::lock_guard<std::mutex> lock(hw_mutex_);
        for (int ch = 0; ch < MUX_NUM_KEYS; ch++) out[ch] = ReadKey(ch);
    }

    void LeerTemperatura() {
        float t = 0;
        std::lock_guard<std::mutex> lock(hw_mutex_);
        bool ok = ReadMax6675(t);
        temp_ok_ = ok;
        if (ok) temp_c_ = t;
    }

    void RevisarProtecciones() {
        LecturaSensor sol, tot;
        corriente_.Snapshot(sol, tot);
        char buf[64];
        if (tot.ok && std::fabs(tot.corriente_a) > LIMITE_CORRIENTE_TOTAL_A) {
            snprintf(buf, sizeof(buf), "sobrecorriente total %.2f A", tot.corriente_a);
            Falla(buf);
        } else if (sol.ok && std::fabs(sol.corriente_a) > LIMITE_CORRIENTE_C0_A) {
            snprintf(buf, sizeof(buf), "sobrecorriente en C0 %.2f A", sol.corriente_a);
            Falla(buf);
        } else if (temp_ok_ && temp_c_ > LIMITE_TEMPERATURA_C) {
            snprintf(buf, sizeof(buf), "temperatura alta %.1f C", temp_c_);
            Falla(buf);
        }
    }

    uint16_t MascaraTeclas() {
        uint16_t m = 0;
        std::lock_guard<std::mutex> lock(hw_mutex_);
        for (int ch = 0; ch < MUX_NUM_KEYS && ch < 12; ch++) {
            if (teclas_[ch]) m |= (1 << ch);
        }
        return m;
    }

    // ---------- Modo Escritura ----------
    // Mientras se oprimen teclas, la celda de salida copia los puntos (vista previa).
    // Al soltar todas las teclas de una celda se reconoce el caracter, se agrega
    // al texto y la celda lo muestra durante ESCRITURA_MANTENER_MS.
    uint16_t Escritura() {
        uint16_t teclas = MascaraTeclas();
        TickType_t ahora = xTaskGetTickCount();
        uint16_t salida = 0;
        for (int c = 0; c < 2; c++) {
            uint8_t m = (teclas >> (6 * c)) & 0x3F;
            uint8_t s = 0;
            if (m) {
                // Se puede formar la letra oprimiendo las teclas juntas o una tras otra
                celda_acum_[c] |= m;
                celda_activa_[c] = true;
                celda_ultimo_[c] = ahora;
                s = celda_acum_[c];
            } else if (celda_activa_[c]) {
                if (ahora - celda_ultimo_[c] >= pdMS_TO_TICKS(espera_ms_)) {
                    uint8_t puntos = celda_acum_[c];
                    celda_activa_[c] = false;
                    celda_acum_[c] = 0;
                    celda_letra_[c] = CaracterCompleto(c, puntos);
                    celda_mostrar_[c] = puntos;
                    celda_hasta_[c] = ahora + pdMS_TO_TICKS(ESCRITURA_MANTENER_MS);
                    s = puntos;
                } else {
                    s = celda_acum_[c];   // todavia esperando: vista previa
                }
            } else if ((int32_t)(celda_hasta_[c] - ahora) > 0) {
                s = celda_mostrar_[c];
            }
            salida |= (uint16_t)s << (6 * c);
        }
        return salida;
    }

    // ---------- Modo Lectura ----------
    // Cada caracter se muestra vel_ms_ menos una pausa corta con los puntos abajo,
    // para que dos letras iguales seguidas se sientan como dos.
    uint16_t Lectura() {
        std::lock_guard<std::mutex> lock(lectura_mutex_);
        if (!lec_activa_) return 0;
        TickType_t trans = xTaskGetTickCount() - lec_t0_;
        int idx = trans / pdMS_TO_TICKS(vel_ms_);
        if (idx >= (int)lec_pasos_.size()) {
            lec_activa_ = false;
            return 0;
        }
        TickType_t fase = trans % pdMS_TO_TICKS(vel_ms_);
        if (fase >= pdMS_TO_TICKS(vel_ms_ - LECTURA_PAUSA_MS)) return 0;
        const PasoBraille& p = lec_pasos_[idx];
        return (uint16_t)p.celda[0] | ((uint16_t)p.celda[1] << 6);
    }

    int PasoLectura() {   // 1..total mientras se muestra, 0 si no hay frase en curso
        if (!lec_activa_) return 0;
        int idx = (xTaskGetTickCount() - lec_t0_) / pdMS_TO_TICKS(vel_ms_);
        return idx < (int)lec_pasos_.size() ? idx + 1 : 0;
    }

    // Prepara la frase y devuelve el deletreo para la voz
    std::string IniciarLectura(const std::string& frase) {
        std::string deletreo;   // silabas: "ho - la / mun - do"
        std::vector<PasoBraille> pasos = CodificarTexto(frase, &deletreo);
        std::lock_guard<std::mutex> lock(lectura_mutex_);
        lec_pasos_ = std::move(pasos);
        lec_frase_ = frase;
        lec_t0_ = xTaskGetTickCount();
        lec_activa_ = !lec_pasos_.empty();
        return deletreo;
    }

    void CambiarVelocidad(int ms) {
        if (ms < LECTURA_VEL_MIN_MS) ms = LECTURA_VEL_MIN_MS;
        if (ms > LECTURA_VEL_MAX_MS) ms = LECTURA_VEL_MAX_MS;
        {
            std::lock_guard<std::mutex> lock(lectura_mutex_);
            if (lec_activa_) {   // conservar el paso actual al cambiar la velocidad
                int idx = (xTaskGetTickCount() - lec_t0_) / pdMS_TO_TICKS(vel_ms_);
                lec_t0_ = xTaskGetTickCount() - idx * pdMS_TO_TICKS(ms);
            }
            vel_ms_ = ms;
        }
        Settings settings("braille", true);
        settings.SetInt("vel_ms", ms);
    }

    void CambiarEspera(int ms) {
        espera_ms_ = ms;
        Settings settings("braille", true);
        settings.SetInt("espera_ms", ms);
    }

    // Devuelve lo que se muestra debajo de la celda de lectura
    std::string CaracterCompleto(int celda, uint8_t puntos) {
        ResultadoBraille r;
        {
            std::lock_guard<std::mutex> lock(texto_mutex_);
            r = traductor_.Procesar(puntos);
            if (!r.prefijo) {
                texto_ += r.texto;
                if (texto_.size() > ESCRITURA_TEXTO_MAX) {
                    size_t i = texto_.size() - ESCRITURA_TEXTO_MAX;
                    while (i < texto_.size() && ((uint8_t)texto_[i] & 0xC0) == 0x80) i++;
                    texto_.erase(0, i);
                }
            }
        }
        ESP_LOGI(TAG, "Celda %d: puntos 0x%02X -> %s%s", celda + 1, puntos,
                 r.prefijo ? "prefijo " : "", r.prefijo ? r.hablado.c_str() : r.texto.c_str());
        if (!r.prefijo && r.reconocido) Anunciar(r.hablado);   // los prefijos no se dicen
        return TraductorBraille::Mostrar(r, puntos);
    }

    void Espacio() {
        std::lock_guard<std::mutex> lock(texto_mutex_);
        texto_ += " ";
        traductor_.Espacio();
    }

    void BorrarUltimo() {
        std::lock_guard<std::mutex> lock(texto_mutex_);
        while (!texto_.empty()) {
            uint8_t c = (uint8_t)texto_.back();
            texto_.pop_back();
            if ((c & 0xC0) != 0x80) break;   // se quito el primer byte del caracter
        }
    }

    // Pendiente: reproducir el audio del caracter (clips locales). Por ahora solo registro.
    void Anunciar(const std::string& hablado) {
        ESP_LOGI(TAG, "Decir: %s", hablado.c_str());
    }

    void ControlarSalidas() {
        if (!pca_.Listo()) return;
        uint16_t deseada = 0;
        int modo = modo_;
        if (modo == kModoFalla) {
            return;   // ya se apago todo en Falla()
        } else if (modo == kModoEscritura) {
            deseada = Escritura();
        } else if (modo == kModoLectura) {
            deseada = Lectura();
        } else if (modo == kModoPrueba) {
            TickType_t ahora = xTaskGetTickCount();
            std::lock_guard<std::mutex> lock(modo_mutex_);
            if (ahora >= prueba_fin_) {
                modo_ = kModoNormal;
                deseada = 0;
            } else if (prueba_secuencia_) {
                int paso = (ahora - prueba_inicio_) / pdMS_TO_TICKS(SECUENCIA_PASO_MS);
                deseada = (paso < 12) ? (1 << paso) : 0;
            } else {
                deseada = prueba_mascara_;
            }
        }
        if (deseada != pca_.Estado()) {
            if (!pca_.SetSalidas(deseada)) {
                Falla("error de comunicacion I2C con el PCA9685");
            }
        }
    }

    PanelDatos DatosPanel() {
        LecturaSensor sol, tot;
        corriente_.Snapshot(sol, tot);
        PanelDatos d;
        d.total_ok = tot.ok;
        d.total_a = tot.corriente_a;
        d.vbus_v = tot.voltaje_bus_v;
        d.punto_ok = sol.ok;
        d.punto_a = sol.corriente_a;
        d.modo = modo_;
        uint16_t teclas = MascaraTeclas();
        {
            std::lock_guard<std::mutex> lock(hw_mutex_);
            d.temp_ok = temp_ok_;
            d.temp_c = temp_c_;
        }
        uint16_t salidas = pca_.Estado();
        TickType_t ahora = xTaskGetTickCount();
        std::lock_guard<std::mutex> lock(texto_mutex_);
        for (int c = 0; c < 2; c++) {
            uint8_t ent = (d.modo == kModoEscritura && celda_activa_[c])
                              ? celda_acum_[c] : (uint8_t)((teclas >> (6 * c)) & 0x3F);
            uint8_t sal = (salidas >> (6 * c)) & 0x3F;
            d.entrada[c] = ent;
            d.salida[c] = sal;
            if (ent) d.letra_entrada[c] = TraductorBraille::Mostrar(traductor_.Previsualizar(ent), ent);
            if (d.modo == kModoEscritura && celda_activa_[c] && !((teclas >> (6 * c)) & 0x3F)) {
                d.espera[c] = (float)(ahora - celda_ultimo_[c]) / pdMS_TO_TICKS(espera_ms_);
            }
            if (sal && d.modo != kModoLectura) {
                bool mostrando = d.modo == kModoEscritura && sal == celda_mostrar_[c] &&
                                 (int32_t)(celda_hasta_[c] - ahora) > 0;
                d.letra_salida[c] = mostrando ? celda_letra_[c]
                                              : TraductorBraille::Mostrar(traductor_.Previsualizar(sal), sal);
            }
        }
        if (d.modo == kModoEscritura) {
            size_t esp = texto_.rfind(' ');
            std::string pal = esp == std::string::npos ? texto_ : texto_.substr(esp + 1);
            size_t i = pal.size();
            int n = 0;
            while (i > 0 && n < 9) {   // ultimos 9 caracteres
                i--;
                if (((uint8_t)pal[i] & 0xC0) != 0x80) n++;
            }
            d.palabra = pal.substr(i);
        }
        if (d.modo == kModoLectura) {
            std::lock_guard<std::mutex> lk(lectura_mutex_);
            d.frase = lec_frase_;
            d.total = lec_pasos_.size();
            d.paso = PasoLectura();
            d.seg_letra = vel_ms_ / 1000.0f;
            if (d.paso > 0) {
                const PasoBraille& p = lec_pasos_[d.paso - 1];
                for (int c = 0; c < 2; c++) d.letra_salida[c] = p.letra[c];
            }
        }
        return d;
    }

    // ---------- Telemetria (pagina web) ----------
    std::string EstadoJson() {
        LecturaSensor sol, tot;
        corriente_.Snapshot(sol, tot);
        PanelDatos d = DatosPanel();
        std::string texto, falla;
        {
            std::lock_guard<std::mutex> lock(texto_mutex_);
            texto = texto_;
        }
        {
            std::lock_guard<std::mutex> lock(modo_mutex_);
            falla = falla_motivo_;
        }
        const char* pantallas[] = {"ninguna", "variables", "escritura", "lectura"};
        int p = display_ ? display_->Pantalla() : 0;
        if (p < 0 || p > 3) p = 0;
        char buf[640];
        snprintf(buf, sizeof(buf),
            "{\"t\":%lu,\"modo\":\"%s\",\"pantalla\":\"%s\",\"tema\":\"%s\","
            "\"total\":{\"ok\":%d,\"a\":%.3f,\"v\":%.2f,\"w\":%.2f,\"max\":%.3f},"
            "\"punto\":{\"ok\":%d,\"a\":%.3f,\"v\":%.2f,\"w\":%.2f,\"max\":%.3f},"
            "\"temp\":{\"ok\":%d,\"c\":%.1f},"
            "\"lim\":{\"total\":%.2f,\"punto\":%.2f,\"temp\":%.1f},"
            "\"salidas\":%u,\"entradas\":%u,\"esp_ms\":%d,\"vel_ms\":%d,",
            (unsigned long)(xTaskGetTickCount() * portTICK_PERIOD_MS), NombreModo(), pantallas[p],
            display_ ? display_->TemaActual() : "",
            tot.ok, tot.corriente_a, tot.voltaje_bus_v, tot.potencia_w, tot.max_corriente_a,
            sol.ok, sol.corriente_a, sol.voltaje_bus_v, sol.potencia_w, sol.max_corriente_a,
            d.temp_ok, d.temp_c,
            LIMITE_CORRIENTE_TOTAL_A, LIMITE_CORRIENTE_C0_A, LIMITE_TEMPERATURA_C,
            (unsigned)pca_.Estado(), (unsigned)MascaraTeclas(), espera_ms_, vel_ms_);
        std::string j = buf;
        j += "\"falla\":\"" + JsonEscapar(falla) + "\",";
        snprintf(buf, sizeof(buf), "\"celdas\":{\"entrada\":[%u,%u],\"salida\":[%u,%u],\"espera\":[%.2f,%.2f]},",
                 d.entrada[0], d.entrada[1], d.salida[0], d.salida[1], d.espera[0], d.espera[1]);
        j += buf;
        j += "\"letras\":{\"entrada\":[\"" + JsonEscapar(d.letra_entrada[0]) + "\",\"" +
             JsonEscapar(d.letra_entrada[1]) + "\"],\"salida\":[\"" + JsonEscapar(d.letra_salida[0]) +
             "\",\"" + JsonEscapar(d.letra_salida[1]) + "\"]},";
        j += "\"palabra\":\"" + JsonEscapar(d.palabra) + "\",\"texto\":\"" + JsonEscapar(texto) + "\",";
        snprintf(buf, sizeof(buf), "\"lectura\":{\"paso\":%d,\"total\":%d,\"seg\":%.1f,", d.paso, d.total,
                 d.seg_letra);
        j += buf;
        j += "\"frase\":\"" + JsonEscapar(d.frase) + "\"}}";
        return j;
    }

    // Teclas de funcion en los canales libres del multiplexor (C12..C15)
    void LeerTeclasFuncion() {
#if TECLAS_FUNCION
        static bool previa[4] = {};
        static bool estable[4] = {};
        bool cruda[4];
        {
            std::lock_guard<std::mutex> lock(hw_mutex_);
            for (int i = 0; i < 4; i++) cruda[i] = ReadKey(MUX_CANAL_ESPACIO + i);
        }
        for (int i = 0; i < 4; i++) {
            bool antes = estable[i];
            if (cruda[i] == previa[i]) estable[i] = cruda[i];
            previa[i] = cruda[i];
            if (estable[i] && !antes) {   // flanco: se acaba de oprimir
                switch (i) {
                    case 0: if (modo_ == kModoEscritura) Espacio(); break;
                    case 1: if (modo_ == kModoEscritura) BorrarUltimo(); break;
                    case 2: ESP_LOGI(TAG, "Tecla Leer: pendiente (por ahora, por voz)"); break;
                    case 3: if (modo_ == kModoEscritura) CambiarModo(kModoNormal); break;
                }
            }
        }
#endif
    }

    // Cambia la pantalla cuando cambia el modo
    void PantallaSegunModo(int anterior, int actual) {
        if (display_ == nullptr || anterior == actual) return;
        if (actual == kModoEscritura) {
            display_->SetPantalla(kPantallaEscritura);
        } else if (actual == kModoLectura) {
            display_->SetPantalla(kPantallaLectura);
        } else if (actual == kModoPrueba || actual == kModoFalla) {
            display_->SetPantalla(kPantallaVariables);
        } else if ((anterior == kModoEscritura && display_->Pantalla() == kPantallaEscritura) ||
                   (anterior == kModoLectura && display_->Pantalla() == kPantallaLectura)) {
            display_->SetPantalla(kPantallaNinguna);
        }
    }

    void IoLoop() {
        bool previa[MUX_NUM_KEYS] = {};
        bool cruda[MUX_NUM_KEYS];
        int ciclo = 0;
        int modo_previo = modo_;
        while (true) {
            // Teclado con antirrebote: un cambio se acepta si se repite en dos lecturas seguidas
            LeerTeclasCrudas(cruda);
            {
                std::lock_guard<std::mutex> lock(hw_mutex_);
                for (int i = 0; i < MUX_NUM_KEYS; i++) {
                    if (cruda[i] == previa[i]) teclas_[i] = cruda[i];
                    previa[i] = cruda[i];
                }
            }
            if (ciclo % (500 / IO_PERIODO_MS) == 0) LeerTemperatura();   // MAX6675 necesita >= 220 ms
            LeerTeclasFuncion();
            // Rafaga de clics del boton BOOT terminada
            if (clics_ > 0 && xTaskGetTickCount() - ultimo_clic_ > pdMS_TO_TICKS(CLICS_VENTANA_MS)) {
                int n = clics_.exchange(0);
                AccionClics(n);
            }
            RevisarProtecciones();
            ControlarSalidas();
            int modo = modo_;
            PantallaSegunModo(modo_previo, modo);
            modo_previo = modo;
            if (display_ != nullptr) {
                int p = display_->Pantalla();
                int cada = (p == kPantallaEscritura || p == kPantallaLectura) ? (100 / IO_PERIODO_MS)
                                                                              : (240 / IO_PERIODO_MS);
                if (p != kPantallaNinguna && ciclo % cada == 0) display_->Actualizar(DatosPanel());
            }
            ciclo++;
            vTaskDelay(pdMS_TO_TICKS(IO_PERIODO_MS));
        }
    }

    void StartIoTask() {
        xTaskCreate([](void* arg) {
            static_cast<TraductorBrailleBoard*>(arg)->IoLoop();
        }, "braille_io", 4096, this, 4, nullptr);
    }

    void InitializeSalidas() {
        if (!I2cHas(PCA9685_I2C_ADDR) || !pca_.Init(i2c_bus_, PCA9685_I2C_ADDR)) {
            ESP_LOGE(TAG, "PCA9685 no disponible: salidas deshabilitadas");
            return;
        }
        HabilitarSalidas(true);   // todas las salidas ya estan en 0
    }

    const char* NombreModo() {
        switch ((int)modo_) {
            case kModoEscritura: return "escritura";
            case kModoPrueba: return "prueba";
            case kModoFalla: return "falla";
            case kModoLectura: return "lectura";
            default: return "normal";
        }
    }

    // ---------- Bus I2C ----------
    void InitializeI2c() {
        i2c_master_bus_config_t cfg = {
            .i2c_port = BRAILLE_I2C_PORT,
            .sda_io_num = BRAILLE_I2C_SDA_PIN,
            .scl_io_num = BRAILLE_I2C_SCL_PIN,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .intr_priority = 0,
            .trans_queue_depth = 0,
            .flags = {
                .enable_internal_pullup = 1,
            },
        };
        esp_err_t err = i2c_new_master_bus(&cfg, &i2c_bus_);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "No se pudo crear el bus I2C: %s", esp_err_to_name(err));
            i2c_bus_ = nullptr;
        }
    }

    void ScanI2c() {
        i2c_found_.clear();
        if (i2c_bus_ == nullptr) {
            return;
        }
        for (uint8_t addr = 0x08; addr < 0x78; addr++) {
            if (i2c_master_probe(i2c_bus_, addr, 50) == ESP_OK) {
                i2c_found_.push_back(addr);
                ESP_LOGI(TAG, "I2C: dispositivo en 0x%02X", addr);
            }
        }
        ESP_LOGI(TAG, "I2C: %d dispositivo(s). Esperados: INA226 0x40, INA219 0x41, PCA9685 0x42",
                 (int)i2c_found_.size());
    }

    bool I2cHas(uint8_t addr) const {
        for (auto a : i2c_found_) {
            if (a == addr) return true;
        }
        return false;
    }

    // ---------- Multiplexor 74HC4067 ----------
    void InitializeMux() {
        gpio_config_t out = {};
        out.pin_bit_mask = (1ULL << MUX_S0_PIN) | (1ULL << MUX_S1_PIN) |
                           (1ULL << MUX_S2_PIN) | (1ULL << MUX_S3_PIN);
        out.mode = GPIO_MODE_OUTPUT;
        ESP_ERROR_CHECK(gpio_config(&out));

        gpio_config_t in = {};
        in.pin_bit_mask = 1ULL << MUX_SIG_PIN;
        in.mode = GPIO_MODE_INPUT;
        in.pull_up_en = GPIO_PULLUP_ENABLE;
        ESP_ERROR_CHECK(gpio_config(&in));
    }

    // Devuelve true si la tecla (0..11) esta oprimida (nivel bajo)
    bool ReadKey(int channel) {
        gpio_set_level(MUX_S0_PIN, channel & 0x1);
        gpio_set_level(MUX_S1_PIN, (channel >> 1) & 0x1);
        gpio_set_level(MUX_S2_PIN, (channel >> 2) & 0x1);
        gpio_set_level(MUX_S3_PIN, (channel >> 3) & 0x1);
        esp_rom_delay_us(5);
        return gpio_get_level(MUX_SIG_PIN) == 0;
    }

    // ---------- MAX6675 ----------
    void InitializeMax6675() {
        gpio_set_level(MAX6675_CS_PIN, 1);
        gpio_set_level(MAX6675_SCK_PIN, 0);
        gpio_config_t out = {};
        out.pin_bit_mask = (1ULL << MAX6675_CS_PIN) | (1ULL << MAX6675_SCK_PIN);
        out.mode = GPIO_MODE_OUTPUT;
        ESP_ERROR_CHECK(gpio_config(&out));
        gpio_set_level(MAX6675_CS_PIN, 1);
        gpio_set_level(MAX6675_SCK_PIN, 0);

        gpio_config_t in = {};
        in.pin_bit_mask = 1ULL << MAX6675_SO_PIN;
        in.mode = GPIO_MODE_INPUT;
        ESP_ERROR_CHECK(gpio_config(&in));
    }

    // Temperatura en grados C. Devuelve false si el termopar esta abierto.
    bool ReadMax6675(float& celsius) {
        uint16_t value = 0;
        gpio_set_level(MAX6675_CS_PIN, 0);
        esp_rom_delay_us(10);
        for (int i = 15; i >= 0; i--) {
            gpio_set_level(MAX6675_SCK_PIN, 0);
            esp_rom_delay_us(10);
            if (gpio_get_level(MAX6675_SO_PIN)) {
                value |= (1 << i);
            }
            gpio_set_level(MAX6675_SCK_PIN, 1);
            esp_rom_delay_us(10);
        }
        gpio_set_level(MAX6675_SCK_PIN, 0);
        gpio_set_level(MAX6675_CS_PIN, 1);

        if (value & 0x4) {
            return false;  // D2 = termopar desconectado
        }
        celsius = (value >> 3) * 0.25f;
        return true;
    }

    static std::string JsonEscapar(const std::string& in) {
        std::string out;
        for (char c : in) {
            if (c == '"' || c == '\\') { out += '\\'; out += c; }
            else if (c == '\n') out += "\\n";
            else out += c;
        }
        return out;
    }

    static std::string LecturaJson(const LecturaSensor& l) {
        if (!l.presente) return "{\"estado\":\"sensor no encontrado\"}";
        if (!l.ok) return "{\"estado\":\"error de lectura I2C\"}";
        char buf[384];
        snprintf(buf, sizeof(buf),
            "{\"corriente_a\":%.3f,\"voltaje_bus_v\":%.2f,\"potencia_w\":%.2f,"
            "\"voltaje_shunt_mv\":%.3f,\"max_corriente_a\":%.3f,\"desborde\":%s}",
            l.corriente_a, l.voltaje_bus_v, l.potencia_w, l.voltaje_shunt_mv,
            l.max_corriente_a, l.desborde ? "true" : "false");
        return std::string(buf);
    }

    // ---------- Herramientas para el agente ----------
    void InitializeTools() {
        auto& mcp = McpServer::GetInstance();

        mcp.AddTool("self.braille.escanear_i2c",
            "Escanea el bus I2C del traductor Braille y dice que modulos responden. "
            "Esperados: INA226 (0x40, corriente de un solenoide), INA219 (0x41, corriente total) "
            "y PCA9685 (0x42, salidas a los solenoides).",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                ScanI2c();
                std::string json = "{\"encontrados\":[";
                char buf[8];
                for (size_t i = 0; i < i2c_found_.size(); i++) {
                    snprintf(buf, sizeof(buf), "\"0x%02X\"", i2c_found_[i]);
                    json += buf;
                    if (i + 1 < i2c_found_.size()) json += ",";
                }
                json += "],\"INA226\":";
                json += I2cHas(INA226_I2C_ADDR) ? "true" : "false";
                json += ",\"INA219\":";
                json += I2cHas(INA219_I2C_ADDR) ? "true" : "false";
                json += ",\"PCA9685\":";
                json += I2cHas(PCA9685_I2C_ADDR) ? "true" : "false";
                json += "}";
                return json;
            });

        mcp.AddTool("self.braille.leer_corriente",
            "Lee los sensores de corriente del traductor Braille: la corriente total de todos los puntos "
            "de lectura (INA219) y la de un solo punto, el punto 1 de la celda 1 (INA226). Da corriente en "
            "amperios, voltaje, potencia y el maximo registrado desde el ultimo reinicio.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                LecturaSensor sol, tot;
                corriente_.Snapshot(sol, tot);
                return "{\"total\":" + LecturaJson(tot) +
                       ",\"un_punto\":" + LecturaJson(sol) + "}";
            });

        mcp.AddTool("self.braille.reiniciar_maximos_corriente",
            "Pone en cero los maximos de corriente registrados por los dos sensores.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                corriente_.ReiniciarMaximos();
                return true;
            });

        mcp.AddTool("self.braille.mostrar_variables",
            "Muestra u oculta en la pantalla las variables del traductor Braille: corriente total, "
            "voltaje de la fuente, corriente de un punto y temperatura de los puntos.",
            PropertyList({Property("mostrar", kPropertyTypeBoolean)}),
            [this](const PropertyList& properties) -> ReturnValue {
                bool mostrar = properties["mostrar"].value<bool>();
                display_->SetPantalla(mostrar ? kPantallaVariables
                                              : (modo_ == kModoEscritura ? kPantallaEscritura : kPantallaNinguna));
                return true;
            });

        mcp.AddTool("self.braille.modo_escritura",
            "Activa o desactiva el Modo Escritura del traductor Braille. En este modo el usuario escribe "
            "en Braille con las teclas (dos celdas de 6 puntos); cada caracter se reconoce unos segundos "
            "despues de soltar las teclas y los puntos de lectura lo muestran. Usalo tambien para 'salir del modo escritura'.",
            PropertyList({Property("activar", kPropertyTypeBoolean)}),
            [this](const PropertyList& properties) -> ReturnValue {
                bool activar = properties["activar"].value<bool>();
                if (!CambiarModo(activar ? kModoEscritura : kModoNormal)) {
                    return std::string("{\"error\":\"modulo de puntos no disponible\"}");
                }
                return std::string("{\"modo\":\"") + NombreModo() + "\"}";
            });

        mcp.AddTool("self.braille.texto_escrito",
            "Devuelve el texto que el usuario ha escrito en Braille en el Modo Escritura. Usalo cuando "
            "pida leer lo que escribio, y leeselo en voz alta tal cual.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                std::lock_guard<std::mutex> lock(texto_mutex_);
                return texto_;
            });

        mcp.AddTool("self.braille.escribir_espacio",
            "Agrega un espacio entre palabras al texto del Modo Escritura.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                Espacio();
                return true;
            });

        mcp.AddTool("self.braille.borrar_ultimo",
            "Borra el ultimo caracter del texto escrito en el Modo Escritura.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                BorrarUltimo();
                return true;
            });

        mcp.AddTool("self.braille.borrar_texto",
            "Borra todo el texto escrito en el Modo Escritura.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                std::lock_guard<std::mutex> lock(texto_mutex_);
                texto_.clear();
                traductor_.Reiniciar();
                return true;
            });

        mcp.AddTool("self.braille.tiempo_confirmacion",
            "Cambia cuantos segundos espera el Modo Escritura, despues de soltar las teclas de una celda, "
            "antes de reconocer el caracter (de 1 a 10 segundos).",
            PropertyList({Property("segundos", kPropertyTypeInteger, ESCRITURA_ESPERA_MS / 1000, 1, 10)}),
            [this](const PropertyList& properties) -> ReturnValue {
                int seg = properties["segundos"].value<int>();
                CambiarEspera(seg * 1000);
                return std::string("{\"segundos\":") + std::to_string(seg) + "}";
            });

        mcp.AddTool("self.braille.modo_lectura",
            "Activa o desactiva el Modo Lectura del traductor Braille. Mientras este activo, cada vez que "
            "el usuario diga algo que no sea una orden para el traductor, llama a self.braille.leer_en_braille "
            "con exactamente lo que dijo.",
            PropertyList({Property("activar", kPropertyTypeBoolean)}),
            [this](const PropertyList& properties) -> ReturnValue {
                bool activar = properties["activar"].value<bool>();
                if (!CambiarModo(activar ? kModoLectura : kModoNormal)) {
                    return std::string("{\"error\":\"modulo de puntos no disponible\"}");
                }
                return std::string("{\"modo\":\"") + NombreModo() + "\"}";
            });

        mcp.AddTool("self.braille.leer_en_braille",
            "Modo Lectura: muestra en los puntos de lectura, por silabas (dos caracteres a la vez, uno en "
            "cada celda), la palabra o frase "
            "que dijo el usuario (activa el Modo Lectura si hace falta). Despues de llamarla, deletrea en voz "
            "alta lo que devuelve 'deletrear', silaba por silaba (las silabas vienen separadas por ' - ' "
            "y las palabras por ' / '), con una pausa de 'segundos_por_paso' entre silabas, y al final di la palabra o frase completa ('decir_al_final'). No agregues otros comentarios.",
            PropertyList({Property("texto", kPropertyTypeString)}),
            [this](const PropertyList& properties) -> ReturnValue {
                std::string texto = properties["texto"].value<std::string>();
                if (modo_ != kModoLectura && !CambiarModo(kModoLectura)) {
                    return std::string("{\"error\":\"modulo de puntos no disponible\"}");
                }
                std::string deletreo = IniciarLectura(texto);
                char seg[16];
                snprintf(seg, sizeof(seg), "%.1f", vel_ms_ / 1000.0f);
                return std::string("{\"deletrear\":\"") + JsonEscapar(deletreo) + "\",\"segundos_por_paso\":" +
                       seg + ",\"decir_al_final\":\"" + JsonEscapar(texto) + "\"}";
            });

        mcp.AddTool("self.braille.velocidad_lectura",
            "Cambia la velocidad del deletreo en el Modo Lectura. 'decimas' es el tiempo que se muestra cada paso (silaba) en "
            "decimas de segundo (5 = medio segundo, 15 = 1,5 segundos, 50 = 5 segundos). Para 'mas rapido' "
            "o 'mas lento' usa self.braille.cambiar_velocidad_lectura.",
            PropertyList({Property("decimas", kPropertyTypeInteger, LECTURA_VELOCIDAD_MS / 100,
                                   LECTURA_VEL_MIN_MS / 100, LECTURA_VEL_MAX_MS / 100)}),
            [this](const PropertyList& properties) -> ReturnValue {
                CambiarVelocidad(properties["decimas"].value<int>() * 100);
                char buf[48];
                snprintf(buf, sizeof(buf), "{\"segundos_por_paso\":%.1f}", vel_ms_ / 1000.0f);
                return std::string(buf);
            });

        mcp.AddTool("self.braille.cambiar_velocidad_lectura",
            "Hace el deletreo del Modo Lectura mas rapido o mas lento, de medio segundo en medio segundo. "
            "'sentido' es 'rapido' o 'lento'.",
            PropertyList({Property("sentido", kPropertyTypeString)}),
            [this](const PropertyList& properties) -> ReturnValue {
                std::string s = properties["sentido"].value<std::string>();
                bool rapido = s.find("rap") != std::string::npos || s.find("RAP") != std::string::npos;
                CambiarVelocidad(vel_ms_ + (rapido ? -LECTURA_VEL_PASO_MS : LECTURA_VEL_PASO_MS));
                char buf[48];
                snprintf(buf, sizeof(buf), "{\"segundos_por_paso\":%.1f}", vel_ms_ / 1000.0f);
                return std::string(buf);
            });

        mcp.AddTool("self.braille.probar_punto",
            "Levanta un punto de lectura del traductor Braille durante unos segundos para probarlo. "
            "Hay dos celdas (1 y 2) de 6 puntos cada una. En el hardware los puntos tambien se llaman "
            "solenoides; al hablar con el usuario di siempre 'punto'.",
            PropertyList({Property("celda", kPropertyTypeInteger, 1, 1, 2),
                          Property("punto", kPropertyTypeInteger, 1, 6),
                          Property("segundos", kPropertyTypeInteger, 1, 1, PRUEBA_MAX_SEGUNDOS)}),
            [this](const PropertyList& properties) -> ReturnValue {
                int celda = properties["celda"].value<int>();
                int punto = properties["punto"].value<int>();
                int seg = properties["segundos"].value<int>();
                if (!CambiarModo(kModoPrueba)) {
                    return std::string("{\"error\":\"modulo de puntos no disponible\"}");
                }
                IniciarPrueba(1 << ((celda - 1) * 6 + punto - 1), false, seg);
                return std::string("{\"probando\":\"celda ") + std::to_string(celda) + " punto " +
                       std::to_string(punto) + "\",\"segundos\":" + std::to_string(seg) + "}";
            });

        mcp.AddTool("self.braille.probar_puntos_en_secuencia",
            "Prueba los 12 puntos de lectura uno por uno, en orden (celda 1 puntos 1 a 6 y luego celda 2), "
            "medio segundo cada uno. Tambien sirve si piden probar los solenoides.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                if (!CambiarModo(kModoPrueba)) {
                    return std::string("{\"error\":\"modulo de puntos no disponible\"}");
                }
                IniciarPrueba(0, true, 0);
                return std::string("{\"probando\":\"secuencia de 12 puntos\"}");
            });

        mcp.AddTool("self.braille.bajar_puntos",
            "Baja todos los puntos de lectura (apaga los solenoides) y termina el Modo Escritura o "
            "cualquier prueba.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                CambiarModo(kModoNormal);
                return true;
            });

        mcp.AddTool("self.braille.estado_puntos",
            "Dice el modo actual del traductor (normal, escritura, prueba o falla), que puntos de lectura "
            "estan levantados y, si hubo una falla, el motivo.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                uint16_t m = pca_.Estado();
                std::string activos;
                for (int i = 0; i < 12; i++) {
                    if ((m >> i) & 1) {
                        if (!activos.empty()) activos += ",";
                        activos += "\"celda " + std::to_string(i / 6 + 1) + " punto " +
                                   std::to_string(i % 6 + 1) + "\"";
                    }
                }
                std::string falla;
                {
                    std::lock_guard<std::mutex> lock(modo_mutex_);
                    falla = falla_motivo_;
                }
                return std::string("{\"modo\":\"") + NombreModo() + "\",\"puntos_levantados\":[" +
                       activos + "],\"falla\":\"" + falla + "\"}";
            });

        mcp.AddTool("self.braille.tema_pantalla",
            "Cambia el tema de color de las pantallas del traductor. Temas: 'oceano' (azul y aguamarina), "
            "'terminal' (negro y verde fosforo) y 'lavanda' (claro, fondo lila).",
            PropertyList({Property("tema", kPropertyTypeString)}),
            [this](const PropertyList& properties) -> ReturnValue {
                std::string tema = properties["tema"].value<std::string>();
                if (!display_->SetTema(tema)) {
                    return std::string("{\"error\":\"tema desconocido; usa oceano, terminal o lavanda\"}");
                }
                return std::string("{\"tema\":\"") + display_->TemaActual() + "\"}";
            });

        mcp.AddTool("self.braille.temperatura_solenoide",
            "Lee la temperatura de los puntos de lectura (solenoides) con el termopar tipo K, en grados Celsius.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                std::lock_guard<std::mutex> lock(hw_mutex_);
                if (!temp_ok_) {
                    return std::string("{\"error\":\"termopar desconectado\"}");
                }
                char buf[48];
                snprintf(buf, sizeof(buf), "{\"temperatura_c\":%.2f}", temp_c_);
                return std::string(buf);
            });

        mcp.AddTool("self.braille.leer_teclado",
            "Lee las 12 teclas del teclado Braille y dice cuales estan oprimidas (1 a 6 = celda 1, 7 a 12 = celda 2).",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                std::string json = "{\"oprimidos\":[";
                bool first = true;
                std::lock_guard<std::mutex> lock(hw_mutex_);
                for (int ch = 0; ch < MUX_NUM_KEYS; ch++) {
                    if (teclas_[ch]) {
                        if (!first) json += ",";
                        json += "\"DI" + std::to_string(ch + 1) + "\"";
                        first = false;
                    }
                }
                json += "]}";
                return json;
            });
    }

public:
    TraductorBrailleBoard() : boot_button_(BOOT_BUTTON_GPIO) {
        InitializeSafeOutputs();
        {
            Settings settings("braille", false);
            espera_ms_ = settings.GetInt("espera_ms", ESCRITURA_ESPERA_MS);
            vel_ms_ = settings.GetInt("vel_ms", LECTURA_VELOCIDAD_MS);
        }
        InitializeSpi();
        InitializeLcdDisplay();
        InitializeButtons();
        InitializeI2c();
        ScanI2c();
        corriente_.Start(i2c_bus_);
        InitializeSalidas();
        InitializeMux();
        InitializeMax6675();
        InitializeTools();
        StartIoTask();
        telemetria_.Start([this]() { return EstadoJson(); },
                          [this](std::string& out, bool forzar) {
                              return display_ != nullptr && display_->CopiaPantalla(out, forzar);
                          });
        if (DISPLAY_BACKLIGHT_PIN != GPIO_NUM_NC) {
            GetBacklight()->RestoreBrightness();
        }
    }

    virtual Led* GetLed() override {
        static SingleLed led(BUILTIN_LED_GPIO);
        return &led;
    }

    virtual AudioCodec* GetAudioCodec() override {
        // Altavoz por ambos canales: el NS4168 reproduce un solo canal segun su pin CTRL
        static NoAudioCodecSimplex audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK, AUDIO_I2S_SPK_GPIO_LRCK, AUDIO_I2S_SPK_GPIO_DOUT, I2S_STD_SLOT_BOTH,
            AUDIO_I2S_MIC_GPIO_SCK, AUDIO_I2S_MIC_GPIO_WS, AUDIO_I2S_MIC_GPIO_DIN, I2S_STD_SLOT_LEFT);
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }

    virtual Backlight* GetBacklight() override {
        static PwmBacklight backlight(DISPLAY_BACKLIGHT_PIN, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
        return &backlight;
    }
};

DECLARE_BOARD(TraductorBrailleBoard);
