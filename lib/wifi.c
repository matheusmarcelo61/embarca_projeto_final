#include <stdio.h>
#include "pico/cyw43_arch.h"
#include "FreeRTOS.h"
#include "task.h"
#include "wifi.h"

// --- CREDENCIAIS ÚNICAS AQUI ---
#define WIFI_SSID      "MM_2.4GHz"
#define WIFI_PASSWORD  "Mariajoao32635237"

static bool _connected = false;

// Task que gerencia a conexão
void wifi_task(void *pv) {
    // Inicializa o chip Wi-Fi
    if (cyw43_arch_init()) {
        printf("[WIFI] Erro ao iniciar hardware!\n");
        vTaskDelete(NULL);
    }
    cyw43_arch_enable_sta_mode();

    while (1) {
        // Se não estiver conectado, tenta conectar
        if (!_connected) {
            printf("[WIFI] Tentando conectar em: %s\n", WIFI_SSID);
            
            // Timeout de 30s
            int err = cyw43_arch_wifi_connect_timeout_ms(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK, 30000);
            
            if (err == 0) {
                printf("[WIFI] Conectado! IP: %s\n", ip4addr_ntoa(&cyw43_state.netif[0].ip_addr));
                _connected = true;
            } else {
                printf("[WIFI] Falha (%d). Tentando novamente em 5s...\n", err);
                _connected = false;
                vTaskDelay(pdMS_TO_TICKS(5000));
            }
        }
        
        // Verifica status periodicamente
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void wifi_start(void) {
    xTaskCreate(wifi_task, "WiFi_Manager", 4096, NULL, 3, NULL); // Prioridade Alta
}

bool wifi_is_connected(void) {
    return _connected;
}