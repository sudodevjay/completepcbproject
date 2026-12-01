/* PC simulator: eeprom.h on a 16 KB file (sim_eeprom.bin in the working
 * folder), so settings survive a simulated restart like on the AT24C128. */
#include <stdio.h>
#include <string.h>
#include "eeprom.h"

#define FILE_NAME "sim_eeprom.bin"

static unsigned char s_mem[EEPROM_SIZE];

static void load(void)
{
    FILE *f = fopen(FILE_NAME, "rb");

    memset(s_mem, 0xFF, sizeof(s_mem));         /* blank chip */
    if (f)
    {
        (void)fread(s_mem, 1, sizeof(s_mem), f);
        fclose(f);
    }
}

bool eeprom_init(void)
{
    load();
    return true;
}

uint8_t eeprom_addr(void)
{
    return 0x50;
}

const char *eeprom_name(void)
{
    return "AT24C128 (simulator file)";
}

bool eeprom_read(uint16_t mem, void *buf, uint16_t len)
{
    if ((uint32_t)mem + len > EEPROM_SIZE)
    {
        return false;
    }
    memcpy(buf, s_mem + mem, len);
    return true;
}

bool eeprom_write(uint16_t mem, const void *buf, uint16_t len)
{
    FILE *f;

    if ((uint32_t)mem + len > EEPROM_SIZE)
    {
        return false;
    }
    memcpy(s_mem + mem, buf, len);
    f = fopen(FILE_NAME, "wb");
    if (!f)
    {
        return false;
    }
    fwrite(s_mem, 1, sizeof(s_mem), f);
    fclose(f);
    return true;
}
