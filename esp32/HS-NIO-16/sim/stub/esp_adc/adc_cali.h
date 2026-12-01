#pragma once
#include "esp_err.h"
typedef struct sim_cali *adc_cali_handle_t;
/* simulator calibration: linear, 4095 = 3300 mV */
esp_err_t adc_cali_raw_to_voltage(adc_cali_handle_t h, int raw, int *mv);
