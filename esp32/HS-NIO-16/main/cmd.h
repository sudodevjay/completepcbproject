/**
  ******************************************************************************
  * @file    cmd.h
  * @brief   ASCII command set, the same on TCP, UDP, MQTT, HTTP (/cmd) and
  *          RS485 (protocol "String"). One command per line, case-insensitive,
  *          channels numbered from 1:
  *
  *   DO1=1 / DO1=0 / DO1=ON / DO1=OFF   output on / off      -> DO1=1
  *   DO1=T                              toggle               -> DO1=0
  *   DO1=P500                           pulse 500 ms         -> DO1=1
  *   DO1?                               read one             -> DO1=1
  *   DO?                                all, DO1 first       -> DO=1000
  *   ALL=1 / ALL=0                      every output         -> DO=1111
  *   DI3?   DI?                         inputs               -> DI3=1 / DI=10100000
  *   AI1?   AI?                         analog in, raw 0..4095 -> AI1=2048 / AI=1,2,3,4
  *   AO1=500  AO1?  AO?                 analog out 0..1000 (0.1 %)
  *   STATUS?                            DI=..;DO=..;AI=..;AO=..
  *   PING                               PONG
  *   anything else                      ERR
  *
  * Unasked events (on every String channel, when the input's "report" is on):
  *   DI3=1      input 3 changed
  *   DO2=0      output 2 changed
  ******************************************************************************
  */
#ifndef __CMD_H
#define __CMD_H

#include "main.h"
#include "util.h"

/* runs one command line, appends the answer (no line ending) to out */
void cmd_exec(const char *line, sb_t *out);

/* the event lines for the EV_ bits from io_take_events(), "\r\n" separated */
void cmd_events(uint32_t ev, sb_t *out);

/* {"di":[..],"do":[..],"ai":[..],"ao":[..]} */
void cmd_status_json(sb_t *out);

/* line assembler for stream channels (TCP, RS485) */
typedef struct
{
    char     buf[64];
    uint8_t  len;
} line_t;

/* feeds bytes; for each complete line calls cmd_exec and sends the answer
 * + "\r\n" through send() */
typedef void (*cmd_send_t)(const char *s, uint16_t len, void *ctx);
void cmd_feed(line_t *l, const uint8_t *data, uint16_t n, cmd_send_t send, void *ctx);

#endif /* __CMD_H */
