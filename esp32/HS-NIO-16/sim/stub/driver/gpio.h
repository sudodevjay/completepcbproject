#pragma once
#include "esp_err.h"
static inline esp_err_t gpio_pullup_en(int pin) { (void)pin; return ESP_OK; }
