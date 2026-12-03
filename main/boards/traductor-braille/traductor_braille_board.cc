// Traductor Braille FryIA - placa propia basada en bread-compact-wifi-lcd.
// Etapa 1: pantalla, audio, bus I2C con escaneo, MAX6675 y teclado por 74HC4067.
// Etapa 2a: sensado de corriente con INA226 e INA219 (current_monitor.h).
// Panel de sensores en pantalla: doble clic en BOOT o por voz (braille_display.h).
// Temas del panel: oceano, terminal, lavanda (pulsacion larga en BOOT o por voz).
// Las salidas del PCA9685 quedan deshabilitadas (OE en alto) en esta etapa.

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
        // Pulsacion larga con el panel visible: cambiar de tema
        boot_button_.OnLongPress([this]() {
            if (display_->PanelVisible()) {
                display_->SiguienteTema();
            }
        });
    }

    // ---------- Tarea de sensores y panel en pantalla ----------
    void LeerEntradas() {
        float t = 0;
        bool teclas[MUX_NUM_KEYS];
        std::lock_guard<std::mutex> lock(hw_mutex_);
        bool ok = ReadMax6675(t);
        for (int ch = 0; ch < MUX_NUM_KEYS; ch++) {
            teclas[ch] = ReadKey(ch);
        }
        temp_ok_ = ok;
        if (ok) temp_c_ = t;
        for (int ch = 0; ch < MUX_NUM_KEYS; ch++) teclas_[ch] = teclas[ch];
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
        std::lock_guard<std::mutex> lock(hw_mutex_);
        d.temp_ok = temp_ok_;
        d.temp_c = temp_c_;
        for (int i = 0; i < MUX_NUM_KEYS && i < 12; i++) d.teclas[i] = teclas_[i];
        return d;
    }

    void SensoresLoop() {
        while (true) {
            LeerEntradas();
            if (display_ != nullptr && display_->PanelVisible()) {
                display_->Actualizar(DatosPanel());
            }
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }

    void StartSensoresTask() {
        xTaskCreate([](void* arg) {
            static_cast<TraductorBrailleBoard*>(arg)->SensoresLoop();
        }, "sensores", 4096, this, 2, nullptr);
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
        InitializeMux();
        InitializeMax6675();
        InitializeTools();
        StartSensoresTask();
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
