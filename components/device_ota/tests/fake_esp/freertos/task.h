#pragma once
#include "FreeRTOS.h"
int xTaskCreate(void (*task)(void*), const char*, unsigned, void*, UBaseType_t, void*);
void vTaskDelay(TickType_t);
void vTaskDelete(void*);
int xTaskNotifyWait(unsigned, unsigned, unsigned*, TickType_t);
