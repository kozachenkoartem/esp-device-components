#pragma once
using TickType_t = unsigned;
using UBaseType_t = unsigned;
constexpr int pdPASS = 1;
constexpr int pdTRUE = 1;
constexpr TickType_t portMAX_DELAY = ~TickType_t{0};
#define pdMS_TO_TICKS(value) (value)
