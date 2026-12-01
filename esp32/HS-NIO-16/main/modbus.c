/**
  ******************************************************************************
  * @file    modbus.c
  * @brief   Modbus slave. See modbus.h.
  ******************************************************************************
  */
#include "modbus.h"
#include "io.h"
#include "net.h"
#include "settings.h"
#include "w5500.h"
#include <string.h>

#define EX_FUNCTION   0x01
#define EX_ADDRESS    0x02
#define EX_VALUE      0x03

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static uint16_t exception(uint8_t *pdu, uint8_t code)
{
    pdu[0] |= 0x80;
    pdu[1] = code;
    return 2;
}

static uint16_t input_reg(uint16_t a)
{
    if (a < AI_COUNT)
    {
        return io_ai((uint8_t)a);
    }
    if (a < 2u * AI_COUNT)
    {
        return io_ai_mv((uint8_t)(a - AI_COUNT));
    }
    {
        uint32_t v = io_ai_val((uint8_t)(a - 2u * AI_COUNT));
        return (uint16_t)((v > 65535u) ? 65535u : v);
    }
}

uint16_t modbus_pdu(uint8_t *pdu, uint16_t len, uint16_t max)
{
    uint8_t fc = pdu[0];
    uint16_t addr, qty;

    if (len < 5)
    {
        return exception(pdu, EX_VALUE);
    }
    addr = get16(pdu + 1);
    qty  = get16(pdu + 3);

    switch (fc)
    {
        case 0x01:  /* read coils */
        case 0x02:  /* read discrete inputs */
        {
            uint16_t count = (fc == 0x01) ? DO_COUNT : DI_COUNT;
            uint8_t nbytes = (uint8_t)((qty + 7u) / 8u);

            if (qty < 1 || qty > 2000)
            {
                return exception(pdu, EX_VALUE);
            }
            if ((uint32_t)addr + qty > count || 2u + nbytes > max)
            {
                return exception(pdu, EX_ADDRESS);
            }
            pdu[1] = nbytes;
            for (uint8_t i = 0; i < nbytes; i++)
            {
                pdu[2 + i] = 0;
            }
            for (uint16_t i = 0; i < qty; i++)
            {
                uint8_t ch = (uint8_t)(addr + i);
                bool v = (fc == 0x01) ? io_do(ch) : io_di(ch);
                if (v)
                {
                    pdu[2 + i / 8] |= (uint8_t)(1u << (i % 8));
                }
            }
            return (uint16_t)(2u + nbytes);
        }

        case 0x03:  /* read holding registers */
        case 0x04:  /* read input registers */
        {
            uint16_t count = (fc == 0x03) ? AO_COUNT : (uint16_t)(3u * AI_COUNT);

            if (qty < 1 || qty > 125)
            {
                return exception(pdu, EX_VALUE);
            }
            if ((uint32_t)addr + qty > count || 2u + 2u * qty > max)
            {
                return exception(pdu, EX_ADDRESS);
            }
            pdu[1] = (uint8_t)(2u * qty);
            for (uint16_t i = 0; i < qty; i++)
            {
                uint16_t a = (uint16_t)(addr + i);
                put16(pdu + 2 + 2 * i, (fc == 0x03) ? io_ao((uint8_t)a) : input_reg(a));
            }
            return (uint16_t)(2u + 2u * qty);
        }

        case 0x05:  /* write single coil: FF00 = on, 0000 = off */
            if (addr >= DO_COUNT)
            {
                return exception(pdu, EX_ADDRESS);
            }
            if (qty != 0xFF00 && qty != 0x0000)
            {
                return exception(pdu, EX_VALUE);
            }
            io_do_set((uint8_t)addr, qty == 0xFF00);
            return 5;   /* echo */

        case 0x06:  /* write single register */
            if (addr >= AO_COUNT)
            {
                return exception(pdu, EX_ADDRESS);
            }
            if (qty > AO_MAX)
            {
                return exception(pdu, EX_VALUE);
            }
            io_ao_set((uint8_t)addr, qty);
            return 5;   /* echo */

        case 0x0F:  /* write multiple coils */
        {
            uint8_t nbytes;

            if (len < 6 || qty < 1 || qty > 1968)
            {
                return exception(pdu, EX_VALUE);
            }
            nbytes = pdu[5];
            if (nbytes != (qty + 7u) / 8u || len < 6u + nbytes)
            {
                return exception(pdu, EX_VALUE);
            }
            if ((uint32_t)addr + qty > DO_COUNT)
            {
                return exception(pdu, EX_ADDRESS);
            }
            for (uint16_t i = 0; i < qty; i++)
            {
                io_do_set((uint8_t)(addr + i), (pdu[6 + i / 8] >> (i % 8)) & 1u);
            }
            return 5;   /* fc, addr, qty */
        }

        case 0x10:  /* write multiple registers */
        {
            uint8_t nbytes;

            if (len < 6 || qty < 1 || qty > 123)
            {
                return exception(pdu, EX_VALUE);
            }
            nbytes = pdu[5];
            if (nbytes != 2u * qty || len < 6u + nbytes)
            {
                return exception(pdu, EX_VALUE);
            }
            if ((uint32_t)addr + qty > AO_COUNT)
            {
                return exception(pdu, EX_ADDRESS);
            }
            for (uint16_t i = 0; i < qty; i++)
            {
                if (get16(pdu + 6 + 2 * i) > AO_MAX)
                {
                    return exception(pdu, EX_VALUE);
                }
            }
            for (uint16_t i = 0; i < qty; i++)
            {
                io_ao_set((uint8_t)(addr + i), get16(pdu + 6 + 2 * i));
            }
            return 5;
        }

        default:
            return exception(pdu, EX_FUNCTION);
    }
}

uint16_t modbus_crc(const uint8_t *p, uint16_t len)
{
    uint16_t crc = 0xFFFF;

    while (len--)
    {
        crc ^= *p++;
        for (uint8_t b = 0; b < 8; b++)
        {
            crc = (crc & 1u) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
        }
    }
    return crc;
}

/* ---- Modbus TCP ------------------------------------------------------------------
 * MBAP header: [transaction 2][protocol 2 = 0][length 2][unit 1], then the PDU.
 * Requests are gathered until the length in the header has arrived. */

static uint8_t  s_buf[260];
static uint8_t  s_ans[260];
static uint16_t s_len;

void modbus_tcp_poll(void)
{
    uint16_t n, need, plen;

    if (!g_settings.mbt_en)
    {
        return;
    }
    w5500_serve(SOCK_MODBUS, g_settings.mbt_port);
    if (!w5500_connected(SOCK_MODBUS))
    {
        s_len = 0;
        return;
    }

    n = w5500_recv(SOCK_MODBUS, s_buf + s_len, (uint16_t)(sizeof(s_buf) - s_len));
    s_len = (uint16_t)(s_len + n);

    while (s_len >= 7)
    {
        need = (uint16_t)(6u + get16(s_buf + 4));
        if (get16(s_buf + 2) != 0 || need < 8 || need > sizeof(s_buf))
        {
            s_len = 0;              /* not Modbus: drop everything */
            w5500_disconnect(SOCK_MODBUS);
            return;
        }
        if (s_len < need)
        {
            return;                 /* wait for the rest */
        }

        /* answer in its own buffer: it can be longer than the request */
        memcpy(s_ans, s_buf, need);
        plen = modbus_pdu(s_ans + 7, (uint16_t)(need - 7u), (uint16_t)(sizeof(s_ans) - 7u));
        put16(s_ans + 4, (uint16_t)(plen + 1u));
        (void)w5500_send(SOCK_MODBUS, s_ans, (uint16_t)(7u + plen));

        s_len = (uint16_t)(s_len - need);
        memmove(s_buf, s_buf + need, s_len);
    }
}
