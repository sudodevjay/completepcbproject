/**
  ******************************************************************************
  * @file    w5500.h
  * @brief   Minimal W5500 driver: TCP server, TCP client and UDP sockets,
  *          polled (no INT pin). Socket buffers (TX and RX each): see s_buf_kb
  *          in w5500.c (socket 4 = BACnet/IP UDP has 4 KB).
  *          Several TCP sockets may serve the same port (each takes one client).
  *          Register level, no HAL: SPI through spi1.c (call spi1_init() first),
  *          CS through GPIO BSRR, delays and timeouts from the DWT cycle counter.
  ******************************************************************************
  */
#ifndef __W5500_H
#define __W5500_H

#include "main.h"

#define W5500_SOCKETS   8u

typedef struct
{
    uint8_t  mac[6];
    uint8_t  ip[4];
    uint8_t  subnet[4];
    uint8_t  gateway[4];
} w5500_config_t;

/* Reset + network setup. Returns false if the chip does not answer. */
bool w5500_init(const w5500_config_t *cfg);

bool w5500_link_up(void);

/* Keeps a server socket listening on port; call every main loop pass. */
void w5500_serve(uint8_t sock, uint16_t port);

bool w5500_connected(uint8_t sock);

/* Non-blocking read of whatever arrived, returns bytes copied (0 = nothing). */
uint16_t w5500_recv(uint8_t sock, uint8_t *buf, uint16_t max);

/* Blocking send (bounded by a timeout), any length. */
bool w5500_send(uint8_t sock, const uint8_t *buf, uint16_t len);

/* Drops the current client; the socket goes back to listening. */
void w5500_disconnect(uint8_t sock);

/* Drops the client at once, without the FIN handshake (DISCON waits for the
 * peer's answer, up to the W5500 retry timeout when it is gone).
 * For a peer that is known to be unreachable. Listening again on the next serve. */
void w5500_close(uint8_t sock);

/* ---- UDP ---- */

/* Keeps a UDP socket open on port (reopens it if needed); call every main loop pass. */
void w5500_udp_serve(uint8_t sock, uint16_t port);

/* Non-blocking: copies one received datagram, returns its length (0 = none).
 * ip / port get the sender. A datagram longer than max is dropped (returns 0). */
uint16_t w5500_udp_recv(uint8_t sock, uint8_t *buf, uint16_t max, uint8_t ip[4], uint16_t *port);

/* Sends one datagram (blocking, bounded by the ARP timeout). A broadcast
 * destination (255.255.255.255 or the subnet broadcast) goes out to MAC
 * FF:FF:FF:FF:FF:FF without ARP. */
bool w5500_udp_send(uint8_t sock, const uint8_t ip[4], uint16_t port, const uint8_t *buf, uint16_t len);

/* ---- status / TCP client ---- */

#define W5500_SOCK_CLOSED       0x00
#define W5500_SOCK_INIT         0x13
#define W5500_SOCK_LISTEN       0x14
#define W5500_SOCK_ESTABLISHED  0x17
#define W5500_SOCK_CLOSE_WAIT   0x1C
#define W5500_SOCK_UDP          0x22

/* socket status register (W5500_SOCK_xxx; others are transient TCP states) */
uint8_t w5500_status(uint8_t sock);

/* TCP client: starts a connect (non-blocking). Poll w5500_status():
 * ESTABLISHED = connected, CLOSED = refused / timed out. */
bool w5500_tcp_connect(uint8_t sock, const uint8_t ip[4], uint16_t port, uint16_t local_port);

/* Subnet broadcast address, e.g. 192.168.1.255 for 192.168.1.x / 255.255.255.0 */
void w5500_broadcast_ip(uint8_t ip[4]);

#endif /* __W5500_H */
