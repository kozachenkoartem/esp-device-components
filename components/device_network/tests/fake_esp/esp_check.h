#pragma once
#define ESP_RETURN_ON_ERROR(expression, tag, ...) do { const auto error = (expression); if (error != ESP_OK) return error; } while (false)
