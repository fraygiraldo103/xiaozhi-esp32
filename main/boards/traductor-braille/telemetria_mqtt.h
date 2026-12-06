// Telemetria por MQTT para la pagina web de FryIA.
// Publica en el servidor MQTT_SERVIDOR:
//   MQTT_TEMA/estado    JSON con variables, modo y datos de cada pantalla (cada MQTT_ESTADO_MS)
//   MQTT_TEMA/pantalla  copia de la pantalla en RLE (cada MQTT_PANTALLA_MS si cambio)
//   MQTT_TEMA/conexion  "en_linea" al conectar
// Usa su propia conexion MQTT, aparte de la que usa XiaoZhi para hablar con el servidor.

#ifndef _TELEMETRIA_MQTT_H_
#define _TELEMETRIA_MQTT_H_

#include "board.h"
#include "system_info.h"
#include "config.h"
#include <mqtt.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <functional>
#include <memory>
#include <string>
#include <atomic>

class TelemetriaMqtt {
public:
    using FuenteEstado = std::function<std::string()>;
    using FuentePantalla = std::function<bool(std::string&, bool)>;

    void Start(FuenteEstado estado, FuentePantalla pantalla) {
#if MQTT_HABILITADO
        estado_ = std::move(estado);
        pantalla_ = std::move(pantalla);
        xTaskCreate([](void* arg) { static_cast<TelemetriaMqtt*>(arg)->Loop(); },
                    "telemetria", 6144, this, 2, nullptr);
#endif
    }

    bool Conectado() const { return conectado_; }

private:
    static constexpr const char* TAG_T = "Telemetria";
    FuenteEstado estado_;
    FuentePantalla pantalla_;
    std::unique_ptr<Mqtt> mqtt_;
    std::atomic<bool> conectado_{false};

    bool Conectar() {
        auto network = Board::GetInstance().GetNetwork();
        if (network == nullptr) return false;
        mqtt_ = network->CreateMqtt(1);
        if (!mqtt_) return false;
        mqtt_->SetKeepAlive(60);
        mqtt_->OnDisconnected([this]() { conectado_ = false; });
        std::string mac = SystemInfo::GetMacAddress();
        std::string id = "fryia-";
        for (char c : mac) if (c != ':') id += c;
        auto r = mqtt_->Connect(MQTT_SERVIDOR, MQTT_PUERTO, id, "", "");
        if (!r) {
            ESP_LOGW(TAG_T, "No se pudo conectar a %s: %s", MQTT_SERVIDOR, r.error().ToString().c_str());
            mqtt_.reset();
            return false;
        }
        ESP_LOGI(TAG_T, "Conectado a %s, tema %s", MQTT_SERVIDOR, MQTT_TEMA);
        conectado_ = true;
        mqtt_->Publish(MQTT_TEMA "/conexion", "en_linea");
        return true;
    }

    void Loop() {
        TickType_t ultimo_estado = 0, ultima_pantalla = 0, ultima_forzada = 0;
        std::string buf;
        vTaskDelay(pdMS_TO_TICKS(8000));   // dejar que XiaoZhi termine de conectarse primero
        while (true) {
            if (!conectado_ || !mqtt_ || !mqtt_->IsConnected()) {
                conectado_ = false;
                mqtt_.reset();
                if (!Conectar()) {
                    vTaskDelay(pdMS_TO_TICKS(MQTT_REINTENTO_MS));
                    continue;
                }
                ultima_forzada = 0;
            }
            TickType_t ahora = xTaskGetTickCount();
            if (ahora - ultimo_estado >= pdMS_TO_TICKS(MQTT_ESTADO_MS)) {
                ultimo_estado = ahora;
                if (estado_ && !mqtt_->Publish(MQTT_TEMA "/estado", estado_())) conectado_ = false;
            }
            if (conectado_ && ahora - ultima_pantalla >= pdMS_TO_TICKS(MQTT_PANTALLA_MS)) {
                ultima_pantalla = ahora;
                bool forzar = ultima_forzada == 0 || ahora - ultima_forzada >= pdMS_TO_TICKS(MQTT_PANTALLA_FORZAR_MS);
                if (pantalla_ && pantalla_(buf, forzar)) {
                    if (forzar) ultima_forzada = ahora ? ahora : 1;
                    if (!mqtt_->Publish(MQTT_TEMA "/pantalla", buf)) conectado_ = false;
                }
            }
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
};

#endif // _TELEMETRIA_MQTT_H_
