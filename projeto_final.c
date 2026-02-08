#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "pico/cyw43_arch.h"

// FreeRTOS
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

// Bibliotecas
#include "lib/ssd1306.h"
#include "lib/bmp280.h"
#include "lib/aht10.h"
#include "lib/wifi.h"
#include "lib/mqtt.h"

// --- CONFIGURAÇÃO DE HARDWARE ---
#define OLED_PORT i2c1
#define OLED_SDA  14
#define OLED_SCL  15
#define OLED_ADDR 0x3C

// Ambos sensores no I2C0
#define SENSOR_PORT i2c0
#define SENSOR_SDA  0
#define SENSOR_SCL  1

// --- CONFIGURAÇÃO UBIDOTS ---
// O tópico deve ser: /v1.6/devices/{label_do_dispositivo}
#define UBIDOTS_TOPIC "/v1.6/devices/estacao-pico"

// --- DADOS GLOBAIS ---
typedef struct {
    float temperatura;
    float pressao;
    float umidade;
    bool valido;
} sensor_data_t;

sensor_data_t global_data;
SemaphoreHandle_t xSensorMutex;
struct bmp280_calib_param bmp_params;
AHT10_Handle aht10;

// --- WRAPPERS AHT10 ---
int aht10_i2c_write(uint8_t addr, const uint8_t *data, uint16_t len) {
    int res = i2c_write_blocking(SENSOR_PORT, addr, data, len, false);
    return res == PICO_ERROR_GENERIC ? -1 : 0;
}

int aht10_i2c_read(uint8_t addr, uint8_t *data, uint16_t len) {
    int res = i2c_read_blocking(SENSOR_PORT, addr, data, len, false);
    return res == PICO_ERROR_GENERIC ? -1 : 0;
}

void aht10_delay_ms(uint32_t ms) {
    sleep_ms(ms);
}

// ==========================================
// TAREFA 1: SENSORES
// ==========================================
void sensor_task(void *pv) {
    int32_t raw_temp, raw_press;
    float temp_c, press_hpa;
    float temp_aht, hum_aht;
    char payload[128]; // Aumentei um pouco por segurança

    while(1) {
        // 1. Leitura BMP280
        bmp280_read_raw(&raw_temp, &raw_press);
        int32_t t_fine = bmp280_convert_temp(raw_temp, &bmp_params);
        temp_c = t_fine / 100.0f;
        uint32_t press_pa = bmp280_convert_pressure(raw_press, raw_temp, &bmp_params);
        press_hpa = press_pa / 100.0f;

        // 2. Leitura AHT10
        bool aht_ok = AHT10_ReadTemperatureHumidity(&aht10, &temp_aht, &hum_aht);
        if (!aht_ok) {
            hum_aht = 0.0f;
            printf("Erro AHT10\n");
        }

        // 3. Atualiza Global
        if(xSemaphoreTake(xSensorMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            global_data.temperatura = temp_c;
            global_data.pressao = press_hpa;
            global_data.umidade = hum_aht;
            global_data.valido = true;
            xSemaphoreGive(xSensorMutex);
        }

        // 4. Envio MQTT (ADAPTADO PARA UBIDOTS)
        if (mqtt_is_connected()) {
            // Formata o JSON com as chaves que aparecerão no painel do Ubidots
            sprintf(payload, "{\"temperatura\": %.2f, \"pressao\": %.2f, \"umidade\": %.2f}", 
                    temp_c, press_hpa, hum_aht);
            
            // Envia para o tópico específico do dispositivo
            mqtt_publish_async(UBIDOTS_TOPIC, payload);
        }
        
        // Envia a cada 2 segundos (Cuidado: contas free do Ubidots podem ter limite de taxa, 
        // se bloquear, aumente para 5000ms)
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

// ==========================================
// TAREFA 2: DISPLAY
// ==========================================
void display_task(void *pv) {
    ssd1306_t *disp = (ssd1306_t *)pv;
    char buf[32];
    float t = 0, p = 0, h = 0;

    while(1) {
        if(xSemaphoreTake(xSensorMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            if(global_data.valido) {
                t = global_data.temperatura;
                p = global_data.pressao;
                h = global_data.umidade;
            }
            xSemaphoreGive(xSensorMutex);
        }

        ssd1306_clear(disp);
        ssd1306_draw_string(disp, 0, 0, 1, "Monitor Ubidots"); // Mudei o título
        
        sprintf(buf, "T: %.1f C", t);
        ssd1306_draw_string(disp, 0, 16, 1, buf);

        sprintf(buf, "P: %.1f hPa", p);
        ssd1306_draw_string(disp, 0, 28, 1, buf);

        sprintf(buf, "U: %.1f %%", h);
        ssd1306_draw_string(disp, 0, 40, 1, buf);

        // Rodapé
        if (mqtt_is_connected()) {
            ssd1306_draw_string(disp, 0, 54, 1, "Nuvem: ON");
        } else if (wifi_is_connected()) {
            ssd1306_draw_string(disp, 0, 54, 1, "Wifi: ON");
        } else {
            ssd1306_draw_string(disp, 0, 54, 1, "Conectando...");
        }

        ssd1306_show(disp);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

// ==========================================
// MAIN 
// ==========================================
int main() {
    stdio_init_all();

    for(int i=0; i<50; i++) {
        if (stdio_usb_connected()) {
            printf("USB Conectado!\n");
            break;
        }
        sleep_ms(100);
    }
    
    printf("=== INICIANDO SISTEMA ===\n");

    // Hardware Init
    i2c_init(OLED_PORT, 400000);
    gpio_set_function(OLED_SDA, GPIO_FUNC_I2C);
    gpio_set_function(OLED_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(OLED_SDA); gpio_pull_up(OLED_SCL);

    i2c_init(SENSOR_PORT, 100000);
    gpio_set_function(SENSOR_SDA, GPIO_FUNC_I2C);
    gpio_set_function(SENSOR_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(SENSOR_SDA); gpio_pull_up(SENSOR_SCL);

    // Periféricos
    static ssd1306_t disp;
    disp.external_vcc = false;
    ssd1306_init(&disp, 128, 64, OLED_ADDR, OLED_PORT);
    
    bmp280_init();
    bmp280_get_calib_params(&bmp_params);

    aht10.iface.i2c_write = aht10_i2c_write;
    aht10.iface.i2c_read = aht10_i2c_read;
    aht10.iface.delay_ms = aht10_delay_ms;
    
    if (!AHT10_Init(&aht10)) printf("FALHA AHT10\n");

    // RTOS Init
    xSensorMutex = xSemaphoreCreateMutex();
    wifi_start(); 
    mqtt_start();

    xTaskCreate(sensor_task, "Sensor", 2048, NULL, 2, NULL);
    xTaskCreate(display_task, "Display", 2048, &disp, 1, NULL);

    vTaskStartScheduler();
    while(1);
}