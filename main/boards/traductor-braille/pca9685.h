// PCA9685: 12 salidas PWM (LED0..LED11 = C0..C11) hacia los optoacopladores.
// Frecuencia maxima del oscilador interno (25 MHz): prescaler 3 -> ~1526 Hz.
// Cada salida activa tiene el ciclo util configurado; los canales se desfasan
// para que no conmuten todos a la vez y repartir los picos de corriente.

#ifndef _PCA9685_H_
#define _PCA9685_H_

#include "config.h"
#include <driver/i2c_master.h>
#include <esp_rom_sys.h>
#include <esp_log.h>
#include <mutex>

class Pca9685 {
private:
    i2c_master_dev_handle_t dev_ = nullptr;
    std::mutex mutex_;
    uint16_t estado_ = 0;   // bit n = salida Cn activa
    bool listo_ = false;

    bool Write(const uint8_t* buf, size_t len) {
        return i2c_master_transmit(dev_, buf, len, 50) == ESP_OK;
    }

    bool WriteReg(uint8_t reg, uint8_t value) {
        uint8_t buf[2] = {reg, value};
        return Write(buf, 2);
    }

    // Llena los 4 registros de un canal (ON_L, ON_H, OFF_L, OFF_H)
    static void Canal(uint8_t* p, int ch, bool activo) {
        if (!activo) {
            p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 0x10;   // completamente apagado
            return;
        }
        uint16_t on = (ch * PCA9685_DESFASE) % 4096;
        uint16_t off = (on + PCA9685_CUENTAS_ON) % 4096;
        p[0] = on & 0xFF; p[1] = on >> 8;
        p[2] = off & 0xFF; p[3] = off >> 8;
    }

public:
    bool Init(i2c_master_bus_handle_t bus, uint8_t addr) {
        if (bus == nullptr) return false;
        i2c_device_config_t cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = addr,
            .scl_speed_hz = 400 * 1000,
            .scl_wait_us = 0,
            .flags = {
                .disable_ack_check = 0,
            },
        };
        if (i2c_master_bus_add_device(bus, &cfg, &dev_) != ESP_OK) return false;

        std::lock_guard<std::mutex> lock(mutex_);
        bool ok = WriteReg(0x00, 0x10);                       // MODE1: dormir para cambiar prescaler
        ok = ok && WriteReg(0xFE, PCA9685_PRESCALER);         // PRE_SCALE
        ok = ok && WriteReg(0x01, 0x04);                      // MODE2: salida totem-pole, sin invertir
        uint8_t todo_off[5] = {0xFA, 0, 0, 0, 0x10};          // ALL_LED: apagado total
        ok = ok && Write(todo_off, 5);
        ok = ok && WriteReg(0x00, 0x20);                      // MODE1: despertar, auto-incremento
        esp_rom_delay_us(600);                                // el oscilador necesita 500 us
        listo_ = ok;
        estado_ = 0;
        ESP_LOGI("PCA9685", "%s (prescaler %d, ~%d Hz, ON %d/4096)",
                 ok ? "listo" : "ERROR al iniciar", PCA9685_PRESCALER,
                 (int)(25000000 / (4096 * (PCA9685_PRESCALER + 1))), PCA9685_CUENTAS_ON);
        return ok;
    }

    bool Listo() const { return listo_; }

    // Activa exactamente las salidas indicadas (bit n = Cn). Una sola escritura I2C.
    bool SetSalidas(uint16_t mascara) {
        if (!listo_) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        uint8_t buf[1 + 12 * 4];
        buf[0] = 0x06;                                        // LED0_ON_L, con auto-incremento
        for (int ch = 0; ch < 12; ch++) {
            Canal(&buf[1 + ch * 4], ch, (mascara >> ch) & 1);
        }
        bool ok = Write(buf, sizeof(buf));
        if (ok) estado_ = mascara;
        return ok;
    }

    bool ApagarTodo() { return SetSalidas(0); }

    uint16_t Estado() const { return estado_; }
};

#endif // _PCA9685_H_
