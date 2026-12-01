/**
  ******************************************************************************
  * @file    eeprom.c
  * @brief   Settings storage in NVS. See eeprom.h.
  ******************************************************************************
  */
#include "eeprom.h"
#include "nvs_flash.h"
#include "nvs.h"
#include <string.h>

#define NS      "hsnio"
#define KEY     "settings"
#define KEY_DO  "do_state"

static bool s_ok;

bool eeprom_init(void)
{
    esp_err_t e = nvs_flash_init();

    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        (void)nvs_flash_erase();
        e = nvs_flash_init();
    }
    s_ok = (e == ESP_OK);
    return s_ok;
}

const char *eeprom_name(void)
{
    return s_ok ? "NVS flash" : "none";
}

bool eeprom_read(uint16_t mem, void *buf, uint16_t len)
{
    nvs_handle_t h;
    size_t n = len;
    esp_err_t e;

    if (!s_ok || mem != 0 || nvs_open(NS, NVS_READONLY, &h) != ESP_OK)
    {
        return false;
    }
    e = nvs_get_blob(h, KEY, buf, &n);
    nvs_close(h);
    return e == ESP_OK && n == len;     /* a different size = an older layout */
}

bool eeprom_write(uint16_t mem, const void *buf, uint16_t len)
{
    nvs_handle_t h;
    esp_err_t e;

    if (!s_ok || mem != 0 || nvs_open(NS, NVS_READWRITE, &h) != ESP_OK)
    {
        return false;
    }
    e = nvs_set_blob(h, KEY, buf, len);
    if (e == ESP_OK)
    {
        e = nvs_commit(h);
    }
    nvs_close(h);
    return e == ESP_OK;
}

bool eeprom_state_read(uint32_t *mask)
{
    nvs_handle_t h;
    size_t n = sizeof(*mask);
    esp_err_t e;

    if (!s_ok || nvs_open(NS, NVS_READONLY, &h) != ESP_OK)
    {
        return false;
    }
    e = nvs_get_blob(h, KEY_DO, mask, &n);
    nvs_close(h);
    return e == ESP_OK && n == sizeof(*mask);
}

bool eeprom_state_write(uint32_t mask)
{
    nvs_handle_t h;
    esp_err_t e;

    if (!s_ok || nvs_open(NS, NVS_READWRITE, &h) != ESP_OK)
    {
        return false;
    }
    e = nvs_set_blob(h, KEY_DO, &mask, sizeof(mask));
    if (e == ESP_OK)
    {
        e = nvs_commit(h);
    }
    nvs_close(h);
    return e == ESP_OK;
}
