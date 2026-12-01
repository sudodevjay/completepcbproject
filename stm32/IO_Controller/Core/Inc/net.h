/**
  ******************************************************************************
  * @file    net.h
  * @brief   W5500 socket plan and the String channels (TCP server / client,
  *          UDP server / client). The W5500 has 8 sockets, one per service:
  *
  *     0, 1  HTTP (web page, two browser connections)
  *     2     TCP server   (String)
  *     3     TCP client   (String)
  *     4     UDP server   (String or BACnet/IP)
  *     5     UDP client   (String)
  *     6     MQTT client
  *     7     Modbus TCP server
  ******************************************************************************
  */
#ifndef __NET_H
#define __NET_H

#include "main.h"

#define SOCK_HTTP0      0u
#define SOCK_HTTP1      1u
#define SOCK_TCPS       2u
#define SOCK_TCPC       3u
#define SOCK_UDPS       4u
#define SOCK_UDPC       5u
#define SOCK_MQTT       6u
#define SOCK_MODBUS     7u

/* W5500 setup from g_settings; false if the chip does not answer */
bool net_init(void);

/* every loop pass while the link is up: all network services */
void net_poll(void);

/* link came up (also the first time) */
void net_link_up(void);

/* link went down: drop every connection */
void net_link_down(void);

/* I/O changes (EV_ bits) to every String channel and MQTT */
void net_events(uint32_t ev);

/* "connected" / "listening" / "off" ... for the web page */
const char *net_state(uint8_t sock);

#endif /* __NET_H */
