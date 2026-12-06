#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

// Traductor Braille FryIA - ESP32-S3 N16R8
// Basada en bread-compact-wifi-lcd. Pines segun el cableado real (3 dic 2026).

#include <driver/gpio.h>

// ---------------- Audio (I2S simplex) ----------------
#define AUDIO_INPUT_SAMPLE_RATE  16000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000

#define AUDIO_I2S_MIC_GPIO_WS   GPIO_NUM_4   // INMP441 WS
#define AUDIO_I2S_MIC_GPIO_SCK  GPIO_NUM_5   // INMP441 SCK
#define AUDIO_I2S_MIC_GPIO_DIN  GPIO_NUM_6   // INMP441 SD
#define AUDIO_I2S_SPK_GPIO_DOUT GPIO_NUM_7   // NS4168 DIN
#define AUDIO_I2S_SPK_GPIO_BCLK GPIO_NUM_15  // NS4168 BCL
#define AUDIO_I2S_SPK_GPIO_LRCK GPIO_NUM_16  // NS4168 LRC

// ---------------- Boton y LED ----------------
#define BUILTIN_LED_GPIO        GPIO_NUM_48
#define BOOT_BUTTON_GPIO        GPIO_NUM_0

// ---------------- Pantalla TFT ST7735 128x160 (SPI) ----------------
#define DISPLAY_BACKLIGHT_PIN GPIO_NUM_42
#define DISPLAY_MOSI_PIN      GPIO_NUM_47
#define DISPLAY_CLK_PIN       GPIO_NUM_21
#define DISPLAY_DC_PIN        GPIO_NUM_40
#define DISPLAY_RST_PIN       GPIO_NUM_45
#define DISPLAY_CS_PIN        GPIO_NUM_41

#ifdef CONFIG_LCD_ST7735_128X160
#define DISPLAY_WIDTH   128
#define DISPLAY_HEIGHT  160
#define DISPLAY_MIRROR_X true
#define DISPLAY_MIRROR_Y true
#define DISPLAY_SWAP_XY false
#define DISPLAY_INVERT_COLOR    false
#define DISPLAY_RGB_ORDER  LCD_RGB_ELEMENT_ORDER_RGB
#define DISPLAY_OFFSET_X  0
#define DISPLAY_OFFSET_Y  0
#define DISPLAY_BACKLIGHT_OUTPUT_INVERT false
#define DISPLAY_SPI_MODE 0
#define DISPLAY_ST7735_INIT 1   // enviar potencia/VCOM/gamma propios del ST7735
#else
#error "Traductor Braille: selecciona la pantalla ST7735 128*160 (CONFIG_LCD_ST7735_128X160)"
#endif

// ---------------- Bus I2C: INA226, INA219, PCA9685 ----------------
#define BRAILLE_I2C_PORT        I2C_NUM_0
#define BRAILLE_I2C_SDA_PIN     GPIO_NUM_17
#define BRAILLE_I2C_SCL_PIN     GPIO_NUM_18
#define BRAILLE_I2C_FREQ_HZ     400000

#define INA226_I2C_ADDR         0x40   // corriente del solenoide C0
#define INA219_I2C_ADDR         0x41   // corriente total (puente A0)
#define PCA9685_I2C_ADDR        0x42   // salidas a solenoides (puente A1)

// OE del PCA9685: activo en bajo. En alto = todas las salidas apagadas.
// Lleva pull-up externo de 10 kOhm a 3,3 V.
#define PCA9685_OE_PIN          GPIO_NUM_8

// Shunts
#define INA226_SHUNT_OHMS       0.100f  // R100 del modulo
#define INA219_SHUNT_OHMS       0.050f  // dos 0,1 Ohm en paralelo (R100 retirada)

// Factores de correccion: medir una corriente conocida con el multimetro y
// poner factor = corriente_multimetro / corriente_que_reporta_el_sensor
#define INA226_FACTOR_CORRECCION 1.000f
#define INA219_FACTOR_CORRECCION 1.000f
#define CORRIENTE_PERIODO_MS     100     // cada cuanto se leen los sensores

// ---------------- PWM de los solenoides (PCA9685) ----------------
// f = 25 MHz / (4096 * (PRESCALER + 1)); el minimo permitido es 3 -> ~1526 Hz
#define PCA9685_PRESCALER       3
#define PCA9685_CICLO_UTIL_PCT  90
#define PCA9685_CUENTAS_ON      (4096 * PCA9685_CICLO_UTIL_PCT / 100)
#define PCA9685_DESFASE         (4096 / 12)   // desfase entre canales

// Protecciones: si se superan, se apagan todas las salidas (OE en alto)
#define LIMITE_CORRIENTE_TOTAL_A  5.0f
#define LIMITE_CORRIENTE_C0_A     0.80f
#define LIMITE_TEMPERATURA_C      70.0f

// Modo Escritura y pruebas
#define IO_PERIODO_MS             20      // lectura del teclado y control de salidas
#define PRUEBA_MAX_SEGUNDOS       5
#define SECUENCIA_PASO_MS         500     // tiempo por solenoide en la prueba en secuencia
#define ESCRITURA_MANTENER_MS     1500    // tiempo que la celda de salida muestra el caracter reconocido
#define ESCRITURA_TEXTO_MAX       120     // bytes de texto escrito que se guardan
#define ESCRITURA_ESPERA_MS       3000    // tiempo sin tocar una celda para reconocer el caracter (por voz: 1-10 s)

// Modo Lectura (voz -> Braille)
#define LECTURA_VELOCIDAD_MS      1500    // tiempo por caracter al deletrear (por voz)
#define LECTURA_VEL_MIN_MS        500
#define LECTURA_VEL_MAX_MS        5000
#define LECTURA_VEL_PASO_MS       500     // paso de "mas rapido" / "mas lento"
#define LECTURA_PAUSA_MS          150     // puntos abajo entre un caracter y el siguiente

// Boton BOOT: tiempo sin clics para dar por terminada una rafaga (1 a 4 clics)
#define CLICS_VENTANA_MS          450

// ---------------- Multiplexor 74HC4067 (teclado) ----------------
#define MUX_S0_PIN              GPIO_NUM_14
#define MUX_S1_PIN              GPIO_NUM_13
#define MUX_S2_PIN              GPIO_NUM_12
#define MUX_S3_PIN              GPIO_NUM_11
#define MUX_SIG_PIN             GPIO_NUM_10
#define MUX_NUM_KEYS            12      // C0..C11 = DI1..DI12, activo en bajo

// Teclas de funcion en los canales libres del multiplexor (mismo cableado que las demas:
// pulsador momentaneo a GND y 10 kOhm a 3,3 V). Poner en 1 solo cuando esten cableadas:
// hoy C12..C15 estan a GND y se leerian como oprimidas todo el tiempo.
#define TECLAS_FUNCION          0
#define MUX_CANAL_ESPACIO       12      // C12: espacio
#define MUX_CANAL_BORRAR        13      // C13: borrar el ultimo caracter
#define MUX_CANAL_LEER          14      // C14: leer el texto (pendiente)
#define MUX_CANAL_SALIR         15      // C15: salir del Modo Escritura

// ---------------- Termopar MAX6675 (SPI por software) ----------------
#define MAX6675_SO_PIN          GPIO_NUM_9
#define MAX6675_CS_PIN          GPIO_NUM_46  // pin de arranque: solo salida
#define MAX6675_SCK_PIN         GPIO_NUM_3   // pin de arranque: solo salida

// ---------------- Telemetria MQTT (pagina web) ----------------
// Servidor MQTT publico: la pagina se conecta al mismo servidor por WebSocket seguro
// (wss://broker.emqx.io:8084/mqtt). Cambia MQTT_TEMA si quieres otro canal; debe
// ser el mismo que se escribe en la pagina.
#define MQTT_HABILITADO           1
#define MQTT_SERVIDOR             "broker.emqx.io"
#define MQTT_PUERTO               1883
#define MQTT_TEMA                 "fryia/tb-8k3m"   // + /estado, /pantalla, /conexion
#define MQTT_ESTADO_MS            500     // variables y modo
#define MQTT_PANTALLA_MS          1000    // copia de la pantalla (solo si cambio)
#define MQTT_PANTALLA_FORZAR_MS   10000   // copia completa aunque no cambie
#define MQTT_REINTENTO_MS         5000

#endif // _BOARD_CONFIG_H_
