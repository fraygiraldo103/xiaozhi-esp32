// Sensado de corriente del traductor Braille.
// INA226 (0x40): solenoide C0, shunt 0,1 Ohm, hasta 0,82 A.
// INA219 (0x41): corriente total del bus de 12 V, shunt 0,05 Ohm, hasta 6,4 A.
// La corriente se calcula a partir del voltaje del shunt: I = Vshunt / Rshunt * factor.

#ifndef _CURRENT_MONITOR_H_
#define _CURRENT_MONITOR_H_

#include "config.h"
#include <driver/i2c_master.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_log.h>
#include <mutex>
#include <cmath>

struct LecturaSensor {
    bool presente = false;      // el sensor respondio al iniciar
    bool ok = false;            // la ultima lectura fue valida
    float corriente_a = 0;
    float voltaje_bus_v = 0;
    float voltaje_shunt_mv = 0;
    float potencia_w = 0;
    float max_corriente_a = 0;  // maximo desde el ultimo reinicio
    bool desborde = false;      // INA219: el shunt supero el rango
};

class SensorIna {
protected:
    i2c_master_dev_handle_t dev_ = nullptr;

    bool WriteReg(uint8_t reg, uint16_t value) {
        uint8_t buf[3] = {reg, (uint8_t)(value >> 8), (uint8_t)(value & 0xFF)};
        return i2c_master_transmit(dev_, buf, 3, 50) == ESP_OK;
    }

    bool ReadReg(uint8_t reg, uint16_t& value) {
        uint8_t buf[2] = {0, 0};
        if (i2c_master_transmit_receive(dev_, &reg, 1, buf, 2, 50) != ESP_OK) {
            return false;
        }
        value = ((uint16_t)buf[0] << 8) | buf[1];
        return true;
    }

    bool AddDevice(i2c_master_bus_handle_t bus, uint8_t addr) {
        i2c_device_config_t cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = addr,
            .scl_speed_hz = 400 * 1000,
            .scl_wait_us = 0,
            .flags = {
                .disable_ack_check = 0,
            },
        };
        return i2c_master_bus_add_device(bus, &cfg, &dev_) == ESP_OK;
    }
};

// ---------------- INA226 ----------------
class Ina226 : public SensorIna {
public:
    bool Init(i2c_master_bus_handle_t bus, uint8_t addr) {
        if (bus == nullptr || !AddDevice(bus, addr)) return false;
        uint16_t id = 0;
        if (!ReadReg(0xFE, id) || id != 0x5449) {   // 0x5449 = "TI"
            ESP_LOGW("INA226", "ID inesperado 0x%04X en 0x%02X", id, addr);
            return false;
        }
        // AVG=16, VBUSCT=1,1 ms, VSHCT=1,1 ms, modo shunt + bus continuo
        return WriteReg(0x00, 0x4527);
    }

    // Vshunt LSB 2,5 uV (con signo). Vbus LSB 1,25 mV.
    bool Read(float rshunt, float factor, LecturaSensor& out) {
        uint16_t sh = 0, bus = 0;
        if (!ReadReg(0x01, sh) || !ReadReg(0x02, bus)) return false;
        float vsh = (int16_t)sh * 2.5e-6f;
        out.voltaje_shunt_mv = vsh * 1000.0f;
        out.voltaje_bus_v = bus * 1.25e-3f;
        out.corriente_a = vsh / rshunt * factor;
        out.potencia_w = out.voltaje_bus_v * out.corriente_a;
        out.desborde = false;
        return true;
    }
};

// ---------------- INA219 ----------------
class Ina219 : public SensorIna {
public:
    bool Init(i2c_master_bus_handle_t bus, uint8_t addr) {
        if (bus == nullptr || !AddDevice(bus, addr)) return false;
        // BRNG=32 V, PGA /8 (+-320 mV), BADC y SADC 12 bits x8 promedios, shunt + bus continuo
        if (!WriteReg(0x00, 0x3DDF)) return false;
        uint16_t check = 0;
        return ReadReg(0x00, check) && check == 0x3DDF;
    }

    // Vshunt LSB 10 uV (con signo). Vbus = (reg >> 3) * 4 mV, bit 0 = desborde.
    bool Read(float rshunt, float factor, LecturaSensor& out) {
        uint16_t sh = 0, bus = 0;
        if (!ReadReg(0x01, sh) || !ReadReg(0x02, bus)) return false;
        float vsh = (int16_t)sh * 10e-6f;
        out.voltaje_shunt_mv = vsh * 1000.0f;
        out.voltaje_bus_v = (bus >> 3) * 4e-3f;
        out.desborde = (bus & 0x1) != 0;
        out.corriente_a = vsh / rshunt * factor;
        out.potencia_w = out.voltaje_bus_v * out.corriente_a;
        return true;
    }
};

// ---------------- Monitor: lee ambos sensores en segundo plano ----------------
class CurrentMonitor {
private:
    Ina226 ina226_;
    Ina219 ina219_;
    LecturaSensor solenoide_;   // INA226
    LecturaSensor total_;       // INA219
    std::mutex mutex_;
    TaskHandle_t task_ = nullptr;

    static void Actualizar(LecturaSensor& dst, const LecturaSensor& nueva, bool ok) {
        dst.ok = ok;
        if (!ok) return;
        dst.corriente_a = nueva.corriente_a;
        dst.voltaje_bus_v = nueva.voltaje_bus_v;
        dst.voltaje_shunt_mv = nueva.voltaje_shunt_mv;
        dst.potencia_w = nueva.potencia_w;
        dst.desborde = nueva.desborde;
        float abs_i = std::fabs(nueva.corriente_a);
        if (abs_i > dst.max_corriente_a) dst.max_corriente_a = abs_i;
    }

    void Loop() {
        while (true) {
            LecturaSensor a, b;
            bool ok_a = solenoide_.presente &&
                        ina226_.Read(INA226_SHUNT_OHMS, INA226_FACTOR_CORRECCION, a);
            bool ok_b = total_.presente &&
                        ina219_.Read(INA219_SHUNT_OHMS, INA219_FACTOR_CORRECCION, b);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (solenoide_.presente) Actualizar(solenoide_, a, ok_a);
                if (total_.presente) Actualizar(total_, b, ok_b);
            }
            vTaskDelay(pdMS_TO_TICKS(CORRIENTE_PERIODO_MS));
        }
    }

public:
    void Start(i2c_master_bus_handle_t bus) {
        solenoide_.presente = ina226_.Init(bus, INA226_I2C_ADDR);
        total_.presente = ina219_.Init(bus, INA219_I2C_ADDR);
        ESP_LOGI("Corriente", "INA226 %s, INA219 %s",
                 solenoide_.presente ? "listo" : "NO encontrado",
                 total_.presente ? "listo" : "NO encontrado");
        if (!solenoide_.presente && !total_.presente) return;
        xTaskCreate([](void* arg) {
            static_cast<CurrentMonitor*>(arg)->Loop();
        }, "corriente", 3072, this, 3, &task_);
    }

    void Snapshot(LecturaSensor& solenoide, LecturaSensor& total) {
        std::lock_guard<std::mutex> lock(mutex_);
        solenoide = solenoide_;
        total = total_;
    }

    void ReiniciarMaximos() {
        std::lock_guard<std::mutex> lock(mutex_);
        solenoide_.max_corriente_a = 0;
        total_.max_corriente_a = 0;
    }
};

#endif // _CURRENT_MONITOR_H_
