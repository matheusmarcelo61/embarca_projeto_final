#ifndef MQTT_H
#define MQTT_H
#include <stdbool.h>
#include "pico/stdlib.h"
#include "lwip/apps/mqtt.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

void mqtt_start(void);
void mqtt_publish_async(const char *topic, const char *payload);
bool mqtt_is_connected(void);

#endif