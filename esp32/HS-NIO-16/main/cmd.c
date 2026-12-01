/**
  ******************************************************************************
  * @file    cmd.c
  * @brief   ASCII command set. See cmd.h.
  ******************************************************************************
  */
#include "cmd.h"
#include "io.h"
#include "settings.h"
#include <string.h>

static void bits(sb_t *out, uint32_t mask, uint8_t count)
{
    for (uint8_t i = 0; i < count; i++)
    {
        sb_chr(out, (mask & (1u << i)) ? '1' : '0');
    }
}

static void ai_list(sb_t *out)
{
    for (uint8_t i = 0; i < AI_COUNT; i++)
    {
        if (i)
        {
            sb_chr(out, ',');
        }
        sb_u32(out, io_ai(i));
    }
}

static void ao_list(sb_t *out)
{
    for (uint8_t i = 0; i < AO_COUNT; i++)
    {
        if (i)
        {
            sb_chr(out, ',');
        }
        sb_u32(out, io_ao(i));
    }
}

static void one(sb_t *out, const char *tag, uint8_t n, uint32_t v)
{
    sb_str(out, tag);
    sb_u32(out, (uint32_t)n + 1u);
    sb_chr(out, '=');
    sb_u32(out, v);
}

static char up(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

/* "DO12" -> tag "DO", channel 11 (0-based); s points past the digits.
 * channel = -1 when there is no number ("DO?") */
static bool split(const char **s, char tag[4], int16_t *ch)
{
    uint8_t n = 0;
    uint32_t v = 0;
    bool digits = false;

    while (n < 3u && **s >= 'A' && **s <= 'Z')
    {
        tag[n++] = *(*s)++;
    }
    tag[n] = '\0';
    while (**s >= '0' && **s <= '9' && v < 100u)
    {
        v = v * 10u + (uint32_t)(*(*s)++ - '0');
        digits = true;
    }
    if (digits && v == 0)
    {
        return false;
    }
    *ch = digits ? (int16_t)(v - 1u) : -1;
    return n > 0;
}

void cmd_exec(const char *line, sb_t *out)
{
    char u[48], tag[4];
    const char *p = u, *arg;
    int16_t ch;
    uint8_t n = 0;
    uint32_t v;

    /* upper-case copy without spaces */
    while (*line && n < sizeof(u) - 1u)
    {
        if (*line != ' ' && *line != '\t')
        {
            u[n++] = up(*line);
        }
        line++;
    }
    u[n] = '\0';

    if (strcmp(u, "PING") == 0)
    {
        sb_str(out, "PONG");
        return;
    }
    if (strcmp(u, "STATUS?") == 0)
    {
        sb_str(out, "DI=");
        bits(out, io_di_mask(), DI_COUNT);
        sb_str(out, ";DO=");
        bits(out, io_do_mask(), DO_COUNT);
        sb_str(out, ";AI=");
        ai_list(out);
        sb_str(out, ";AO=");
        ao_list(out);
        return;
    }
    if (strcmp(u, "ALL=1") == 0 || strcmp(u, "ALL=ON") == 0 ||
        strcmp(u, "ALL=0") == 0 || strcmp(u, "ALL=OFF") == 0)
    {
        io_do_all(u[4] == '1' || u[5] == 'N');
        sb_str(out, "DO=");
        bits(out, io_do_mask(), DO_COUNT);
        return;
    }

    if (!split(&p, tag, &ch))
    {
        sb_str(out, "ERR");
        return;
    }
    arg = p;

    if (strcmp(tag, "DO") == 0)
    {
        if (ch < 0 && strcmp(arg, "?") == 0)
        {
            sb_str(out, "DO=");
            bits(out, io_do_mask(), DO_COUNT);
            return;
        }
        if (ch < 0 || ch >= (int16_t)DO_COUNT)
        {
            sb_str(out, "ERR");
            return;
        }
        if (strcmp(arg, "=1") == 0 || strcmp(arg, "=ON") == 0)
        {
            io_do_set((uint8_t)ch, true);
        }
        else if (strcmp(arg, "=0") == 0 || strcmp(arg, "=OFF") == 0)
        {
            io_do_set((uint8_t)ch, false);
        }
        else if (strcmp(arg, "=T") == 0 || strcmp(arg, "=TOGGLE") == 0)
        {
            io_do_toggle((uint8_t)ch);
        }
        else if (arg[0] == '=' && arg[1] == 'P' && parse_u32(arg + 2, 600000u, &v) && v > 0)
        {
            io_do_pulse((uint8_t)ch, (uint16_t)((v > 65535u) ? 65535u : v));
        }
        else if (strcmp(arg, "?") != 0)
        {
            sb_str(out, "ERR");
            return;
        }
        one(out, "DO", (uint8_t)ch, io_do((uint8_t)ch));
        return;
    }

    if (strcmp(tag, "DI") == 0 && strcmp(arg, "?") == 0)
    {
        if (ch < 0)
        {
            sb_str(out, "DI=");
            bits(out, io_di_mask(), DI_COUNT);
        }
        else if (ch < (int16_t)DI_COUNT)
        {
            one(out, "DI", (uint8_t)ch, io_di((uint8_t)ch));
        }
        else
        {
            sb_str(out, "ERR");
        }
        return;
    }

    if (strcmp(tag, "AI") == 0 && strcmp(arg, "?") == 0)
    {
        if (ch < 0)
        {
            sb_str(out, "AI=");
            ai_list(out);
        }
        else if (ch < (int16_t)AI_COUNT)
        {
            one(out, "AI", (uint8_t)ch, io_ai((uint8_t)ch));
        }
        else
        {
            sb_str(out, "ERR");
        }
        return;
    }

    if (strcmp(tag, "AO") == 0)
    {
        if (ch < 0 && strcmp(arg, "?") == 0)
        {
            sb_str(out, "AO=");
            ao_list(out);
            return;
        }
        if (ch < 0 || ch >= (int16_t)AO_COUNT)
        {
            sb_str(out, "ERR");
            return;
        }
        if (arg[0] == '=' && parse_u32(arg + 1, AO_MAX, &v))
        {
            io_ao_set((uint8_t)ch, (uint16_t)v);
        }
        else if (strcmp(arg, "?") != 0)
        {
            sb_str(out, "ERR");
            return;
        }
        one(out, "AO", (uint8_t)ch, io_ao((uint8_t)ch));
        return;
    }

    sb_str(out, "ERR");
}

void cmd_events(uint32_t ev, sb_t *out)
{
    for (uint8_t i = 0; i < DI_COUNT; i++)
    {
        if ((ev & EV_DI(i)) && g_settings.di[i].report)
        {
            one(out, "DI", i, io_di(i));
            sb_str(out, "\r\n");
        }
    }
    for (uint8_t i = 0; i < DO_COUNT; i++)
    {
        if (ev & EV_DO(i))
        {
            one(out, "DO", i, io_do(i));
            sb_str(out, "\r\n");
        }
    }
}

static void json_arr(sb_t *out, const char *key, uint8_t count, uint32_t (*get)(uint8_t))
{
    sb_chr(out, '"');
    sb_str(out, key);
    sb_str(out, "\":[");
    for (uint8_t i = 0; i < count; i++)
    {
        if (i)
        {
            sb_chr(out, ',');
        }
        sb_u32(out, get(i));
    }
    sb_chr(out, ']');
}

static uint32_t get_di(uint8_t n) { return io_di(n); }
static uint32_t get_do(uint8_t n) { return io_do(n); }
static uint32_t get_ai(uint8_t n) { return io_ai(n); }
static uint32_t get_ao(uint8_t n) { return io_ao(n); }

void cmd_status_json(sb_t *out)
{
    sb_chr(out, '{');
    json_arr(out, "di", DI_COUNT, get_di);
    sb_chr(out, ',');
    json_arr(out, "do", DO_COUNT, get_do);
    sb_chr(out, ',');
    json_arr(out, "ai", AI_COUNT, get_ai);
    sb_chr(out, ',');
    json_arr(out, "ao", AO_COUNT, get_ao);
    sb_chr(out, '}');
}

void cmd_feed(line_t *l, const uint8_t *data, uint16_t n, cmd_send_t send, void *ctx)
{
    for (uint16_t i = 0; i < n; i++)
    {
        char c = (char)data[i];

        if (c == '\r' || c == '\n')
        {
            if (l->len > 0)
            {
                char ans[96];
                sb_t sb;

                l->buf[l->len] = '\0';
                l->len = 0;
                sb_init(&sb, ans, sizeof(ans));
                cmd_exec(l->buf, &sb);
                sb_str(&sb, "\r\n");
                send(ans, sb.len, ctx);
            }
        }
        else if (l->len < sizeof(l->buf) - 1u)
        {
            l->buf[l->len++] = c;
        }
    }
}
