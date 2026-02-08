#include "mqtt.h"
#include <string.h>
#include "wifi.h" 
#include "pico/cyw43_arch.h"
#include "lwip/dns.h" 

// --- CONFIGURAÇÃO UBIDOTS ---
#define MQTT_BROKER_HOST "industrial.api.ubidots.com"
#define MQTT_PORT        1883
#define MQTT_USER        "BBUS-0Fdh1tDAHOEct3sKkVVnvqS4pAzGk3" // SEU TOKEN
#define MQTT_PASS        NULL 

typedef struct {
    char topic[64];
    char payload[128]; 
} mqtt_msg_t;

static mqtt_client_t *client = NULL;
static ip_addr_t broker_ip;
static bool _connected = false;
static bool _dns_solved = false; 
static QueueHandle_t xQueueMQTT = NULL;

// Callback: Status da Conexão
static void mqtt_connection_cb(mqtt_client_t *client, void *arg, mqtt_connection_status_t status) {
    if (status == MQTT_CONNECT_ACCEPTED) {
        printf("[MQTT] Conectado!\n");
        _connected = true;
    } else {
        printf("[MQTT] Recusado: %d\n", status);
        _connected = false;
    }
}

// Callback: Confirmação de envio (Vazio, apenas para cumprir protocolo)
static void mqtt_pub_cb(void *arg, err_t result) {
    if(result != ERR_OK) printf("[MQTT] Erro pub: %d\n", result);
}

// Callback: DNS
void dns_callback(const char *name, const ip_addr_t *ipaddr, void *callback_arg) {
    if (ipaddr) {
        broker_ip = *ipaddr;
        _dns_solved = true;
        printf("[DNS] IP: %s\n", ipaddr_ntoa(ipaddr));
    } else {
        printf("[DNS] Falha\n");
    }
}

// Função auxiliar para resetar o cliente com segurança
void force_disconnect_and_clean() {
    _connected = false;
    if (client != NULL) {
        printf("[MQTT] Limpando cliente da memoria...\n");
        cyw43_arch_lwip_begin();
        mqtt_client_free(client);
        client = NULL;
        cyw43_arch_lwip_end();
    }
}

void mqtt_process_task(void *pv) {
    mqtt_msg_t msg_temp;

    while (1) {
        if (wifi_is_connected()) {
            
            // 1. DNS (Se necessário)
            if (!_dns_solved) {
                cyw43_arch_lwip_begin();
                err_t err = dns_gethostbyname(MQTT_BROKER_HOST, &broker_ip, dns_callback, NULL);
                cyw43_arch_lwip_end();
                
                if (err == ERR_OK) _dns_solved = true;

                // Espera DNS resolver
                int timeout = 0;
                while(!_dns_solved && timeout < 50) { // 5 seg
                    vTaskDelay(pdMS_TO_TICKS(100));
                    timeout++;
                }
                if(!_dns_solved) {
                    printf("[DNS] Timeout. Tentando de novo...\n");
                    vTaskDelay(pdMS_TO_TICKS(2000));
                    continue; 
                }
            }

            // 2. Garantir que o Cliente Existe
            if (client == NULL) {
                cyw43_arch_lwip_begin();
                client = mqtt_client_new();
                cyw43_arch_lwip_end();
                
                if (client == NULL) {
                    printf("[MQTT] FALHA FATAL: Sem memoria RAM para MQTT.\n");
                    vTaskDelay(pdMS_TO_TICKS(5000));
                    continue;
                }
            }

            // 3. Conectar (Se desconectado)
            if (!_connected && _dns_solved && client != NULL) {
                struct mqtt_connect_client_info_t ci = {0};
                ci.client_id = "pico_w_st_final"; 
                ci.client_user = MQTT_USER; 
                ci.client_pass = MQTT_PASS; 
                ci.keep_alive = 60;
                
                printf("[MQTT] Conectando...\n");
                cyw43_arch_lwip_begin();
                err_t err = mqtt_client_connect(client, &broker_ip, MQTT_PORT, mqtt_connection_cb, NULL, &ci);
                cyw43_arch_lwip_end();
                
                if (err != ERR_OK) {
                    printf("[MQTT] Erro connect (%d). Reiniciando cliente.\n", err);
                    force_disconnect_and_clean(); // <--- O SEGREDO ESTÁ AQUI
                    vTaskDelay(pdMS_TO_TICKS(3000));
                    continue;
                }
                
                // Espera estabilizar
                vTaskDelay(pdMS_TO_TICKS(1000));
            }

            // 4. Processar Envio
            if (_connected && client != NULL) {
                if (xQueueReceive(xQueueMQTT, &msg_temp, pdMS_TO_TICKS(100)) == pdTRUE) {
                    
                    cyw43_arch_lwip_begin();
                    err_t err = mqtt_publish(client, msg_temp.topic, msg_temp.payload, strlen(msg_temp.payload), 0, 0, mqtt_pub_cb, NULL);
                    cyw43_arch_lwip_end();
                    
                    if (err == ERR_OK) {
                        printf("[MQTT] >> %s\n", msg_temp.payload);
                    } else {
                        printf("[MQTT] Falha envio (%d). Reiniciando.\n", err);
                        force_disconnect_and_clean(); // <--- RESET IMEDIATO SE FALHAR ENVIO
                    }
                }
            }

        } else {
            // Se cair o Wi-Fi, limpamos tudo
            if (_connected) {
                printf("[WIFI] Caiu. Resetando MQTT.\n");
                force_disconnect_and_clean();
            }
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
}

void mqtt_start(void) {
    xQueueMQTT = xQueueCreate(10, sizeof(mqtt_msg_t));
    xTaskCreate(mqtt_process_task, "MQTT_Task", 4096, NULL, 2, NULL);
}

void mqtt_publish_async(const char *topic, const char *payload) {
    if (xQueueMQTT) {
        mqtt_msg_t msg;
        strncpy(msg.topic, topic, sizeof(msg.topic)-1);
        strncpy(msg.payload, payload, sizeof(msg.payload)-1);
        xQueueSend(xQueueMQTT, &msg, 0);
    }
}

bool mqtt_is_connected(void) {
    return _connected;
}