/* PC simulator: NVS on a file (sim_hw.c) */
#pragma once
#include "esp_err.h"
esp_err_t nvs_flash_init(void);
esp_err_t nvs_flash_erase(void);
