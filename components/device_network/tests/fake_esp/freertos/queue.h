#pragma once
#include <cstddef>
struct FakeQueue;
using QueueHandle_t = FakeQueue*;
QueueHandle_t xQueueCreate(size_t capacity, size_t size);
int xQueueSend(QueueHandle_t queue, const void* value, unsigned timeout);
int xQueueReceive(QueueHandle_t queue, void* value, unsigned timeout);
unsigned uxQueueMessagesWaiting(QueueHandle_t queue);
