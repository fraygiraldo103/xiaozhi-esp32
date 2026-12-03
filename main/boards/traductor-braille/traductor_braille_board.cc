// Traductor Braille FryIA - placa propia basada en bread-compact-wifi-lcd.
// Etapa 1: pantalla, audio, bus I2C con escaneo, MAX6675 y teclado por 74HC4067.
// Etapa 2a: sensado de corriente con INA226 e INA219 (current_monitor.h).
// Panel de sensores en pantalla: doble clic en BOOT o por voz (braille_display.h).
// Temas del panel: oceano, terminal, lavanda (pulsacion larga en BOOT o por voz).
// Etapa 2b: salidas a solenoides por PCA9685 (~1526 Hz, 90 %), Modo Escritura
// (cada pulsador DIn activa la salida C(n-1)), pruebas y protecciones.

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
#include "pca9685.h"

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

    // Lecturas en cache (las actualiza la tarea de sensores cada 500 ms)
    std::mutex hw_mutex_;          // protege el multiplexor y el MAX6675
    bool temp_ok_ = false;
    float temp_c_ = 0;
    bool teclas_[MUX_NUM_KEYS] = {};

    // Salidas y modos
    enum Modo { kModoNormal = 0, kModoEscritura = 1, kModoPrueba = 2, kModoFalla = 3 };
    Pca9685 pca_;
    std::atomic<int> modo_{kModoNormal};
    std::mutex modo_mutex_;
    std::string falla_motivo_;
    uint16_t prueba_mascara_ = 0;     // salidas de la prueba simple
    bool prueba_secuencia_ = false;   // recorrer C0..C11 uno por uno
    TickType_t prueba_inicio_ = 0;
    TickType_t prueba_fin_ = 0;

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

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });
        // Doble clic: mostrar u ocultar el panel de sensores
        boot_button_.OnDoubleClick([this]() {
            display_->SetPanelVisible(!display_->PanelVisible());
            if (display_->PanelVisible()) display_->Actualizar(DatosPanel());
        });
        // Triple clic: activar o desactivar el Modo Escritura
        boot_button_.OnMultipleClick([this]() {
            bool activar = modo_ != kModoEscritura;
            CambiarModo(activar ? kModoEscritura : kModoNormal);
            display_->SetPanelVisible(true);
            display_->Actualizar(DatosPanel());
        }, 3);
        // Pulsacion larga con el panel visible: cambiar de tema
        boot_button_.OnLongPress([this]() {
            if (display_->PanelVisible()) {
                display_->SiguienteTema();
            }
        });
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

    void ControlarSalidas() {
        if (!pca_.Listo()) return;
        uint16_t deseada = 0;
        int modo = modo_;
        if (modo == kModoFalla) {
            return;   // ya se apago todo en Falla()
        } else if (modo == kModoEscritura) {
            deseada = MascaraTeclas();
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
        d.max_a = tot.max_corriente_a;
        d.c0_ok = sol.ok;
        d.c0_a = sol.corriente_a;
        d.modo = modo_;
        uint16_t salidas = pca_.Estado();
        std::lock_guard<std::mutex> lock(hw_mutex_);
        d.temp_ok = temp_ok_;
        d.temp_c = temp_c_;
        for (int i = 0; i < MUX_NUM_KEYS && i < 12; i++) {
            d.teclas[i] = teclas_[i] || ((salidas >> i) & 1);
        }
        return d;
    }

    void IoLoop() {
        bool previa[MUX_NUM_KEYS] = {};
        bool cruda[MUX_NUM_KEYS];
        int ciclo = 0;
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
            RevisarProtecciones();
            ControlarSalidas();
            if (ciclo % (240 / IO_PERIODO_MS) == 0 && display_ != nullptr && display_->PanelVisible()) {
                display_->Actualizar(DatosPanel());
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
            "Lee los sensores de corriente del traductor Braille: la corriente total del bus de 12 V "
            "de los solenoides (INA219) y la del solenoide C0 (INA226). Da corriente en amperios, "
            "voltaje, potencia y el maximo registrado desde el ultimo reinicio.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                LecturaSensor sol, tot;
                corriente_.Snapshot(sol, tot);
                return "{\"total_INA219\":" + LecturaJson(tot) +
                       ",\"solenoide_C0_INA226\":" + LecturaJson(sol) + "}";
            });

        mcp.AddTool("self.braille.reiniciar_maximos_corriente",
            "Pone en cero los maximos de corriente registrados por los dos sensores.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                corriente_.ReiniciarMaximos();
                return true;
            });

        mcp.AddTool("self.braille.pantalla_sensores",
            "Muestra u oculta en la pantalla el panel de sensores del traductor Braille "
            "(corriente, voltaje, temperatura y estado de los 12 pulsadores).",
            PropertyList({Property("mostrar", kPropertyTypeBoolean)}),
            [this](const PropertyList& properties) -> ReturnValue {
                bool mostrar = properties["mostrar"].value<bool>();
                display_->SetPanelVisible(mostrar);
                if (mostrar) display_->Actualizar(DatosPanel());
                return true;
            });

        mcp.AddTool("self.braille.modo_escritura",
            "Activa o desactiva el Modo Escritura del traductor Braille: el sistema lee los 12 "
            "pulsadores y activa el solenoide correspondiente mientras el pulsador este oprimido "
            "(DI1 activa C0 ... DI12 activa C11).",
            PropertyList({Property("activar", kPropertyTypeBoolean)}),
            [this](const PropertyList& properties) -> ReturnValue {
                bool activar = properties["activar"].value<bool>();
                if (!CambiarModo(activar ? kModoEscritura : kModoNormal)) {
                    return std::string("{\"error\":\"PCA9685 no disponible\"}");
                }
                if (activar) {
                    display_->SetPanelVisible(true);
                    display_->Actualizar(DatosPanel());
                }
                return std::string("{\"modo\":\"") + NombreModo() + "\"}";
            });

        mcp.AddTool("self.braille.probar_solenoide",
            "Prueba un solenoide del traductor Braille: activa la salida indicada (1 a 12, que "
            "corresponden a C0..C11) durante unos segundos y luego la apaga.",
            PropertyList({Property("numero", kPropertyTypeInteger, 1, 12),
                          Property("segundos", kPropertyTypeInteger, 1, 1, PRUEBA_MAX_SEGUNDOS)}),
            [this](const PropertyList& properties) -> ReturnValue {
                int n = properties["numero"].value<int>();
                int seg = properties["segundos"].value<int>();
                if (!CambiarModo(kModoPrueba)) {
                    return std::string("{\"error\":\"PCA9685 no disponible\"}");
                }
                IniciarPrueba(1 << (n - 1), false, seg);
                display_->SetPanelVisible(true);
                return std::string("{\"probando\":\"C") + std::to_string(n - 1) +
                       "\",\"segundos\":" + std::to_string(seg) + "}";
            });

        mcp.AddTool("self.braille.probar_secuencia",
            "Prueba los 12 solenoides uno por uno, en orden (C0 a C11), medio segundo cada uno.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                if (!CambiarModo(kModoPrueba)) {
                    return std::string("{\"error\":\"PCA9685 no disponible\"}");
                }
                IniciarPrueba(0, true, 0);
                display_->SetPanelVisible(true);
                return std::string("{\"probando\":\"secuencia C0 a C11\"}");
            });

        mcp.AddTool("self.braille.apagar_solenoides",
            "Apaga todos los solenoides y sale del Modo Escritura o de cualquier prueba.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                CambiarModo(kModoNormal);
                return true;
            });

        mcp.AddTool("self.braille.estado_salidas",
            "Dice el modo actual del traductor (normal, escritura, prueba o falla), que solenoides "
            "estan activos y, si hubo una falla, el motivo.",
            PropertyList(), [this](const PropertyList&) -> ReturnValue {
                uint16_t m = pca_.Estado();
                std::string activos;
                for (int i = 0; i < 12; i++) {
                    if ((m >> i) & 1) {
                        if (!activos.empty()) activos += ",";
                        activos += "\"C" + std::to_string(i) + "\"";
                    }
                }
                std::string falla;
                {
                    std::lock_guard<std::mutex> lock(modo_mutex_);
                    falla = falla_motivo_;
                }
                return std::string("{\"modo\":\"") + NombreModo() + "\",\"activos\":[" +
                       activos + "],\"falla\":\"" + falla + "\"}";
            });

        mcp.AddTool("self.braille.tema_pantalla",
            "Cambia el tema de color del panel de sensores. Temas: 'oceano' (azul y aguamarina), "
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
            "Lee la temperatura del solenoide con el termopar tipo K (MAX6675), en grados Celsius.",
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
            "Lee los 12 pulsadores del teclado Braille (DI1 a DI12) y dice cuales estan oprimidos.",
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
