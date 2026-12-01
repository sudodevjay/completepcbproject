/**
  ******************************************************************************
  * @file    w5500.h
  * @brief   Socket API of the STM32 IO_Controller (there it drove the W5500
  *          registers). On the ESP32-S3 the W5500 is driven by ESP-IDF's
  *          esp_eth driver + lwIP, and sock.c maps these calls onto
  *          non-blocking lwIP sockets, so http/net/mqtt/modbus/bacnet run
  *          unchanged. Socket numbers 0..7 are the plan in net.h.
  *          Several TCP sockets may serve the same port (each takes one client).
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
    bool     dhcp;
} w5500_config_t;

/* Ethernet start (W5500 + lwIP). Returns false if the chip does not answer. */
bool w5500_init(const w5500_config_t *cfg);

/* cable in and an IP address in use (static, or from DHCP) */
bool w5500_link_up(void);

/* the address in use (from DHCP or the static setup) */
void w5500_current_ip(uint8_t ip[4], uint8_t subnet[4], uint8_t gateway[4]);

/* Keeps a server socket listening on port; call every main loop pass. */
void w5500_serve(uint8_t sock, uint16_t port);

bool w5500_connected(uint8_t sock);

/* Non-blocking read of whatever arrived, returns bytes copied (0 = nothing). */
uint16_t w5500_recv(uint8_t sock, uint8_t *buf, uint16_t max);

/* Blocking send (bounded by a timeout), any length. */
bool w5500_send(uint8_t sock, const uint8_t *buf, uint32_t len);

/* Drops the current client; the socket goes back to listening. */
void w5500_disconnect(uint8_t sock);

/* Drops the client at once with a reset (no FIN handshake). */
void w5500_close(uint8_t sock);

/* ---- UDP ---- */

/* Keeps a UDP socket open on port (reopens it if needed); call every main loop pass. */
void w5500_udp_serve(uint8_t sock, uint16_t port);

/* Non-blocking: copies one received datagram, returns its length (0 = none).
 * ip / port get the sender. */
uint16_t w5500_udp_recv(uint8_t sock, uint8_t *buf, uint16_t max, uint8_t ip[4], uint16_t *port);

/* Sends one datagram (broadcast addresses allowed). */
bool w5500_udp_send(uint8_t sock, const uint8_t ip[4], uint16_t port, const uint8_t *buf, uint16_t len);

/* ---- status / TCP client ---- */

#define W5500_SOCK_CLOSED       0x00
#define W5500_SOCK_INIT         0x13
#define W5500_SOCK_LISTEN       0x14
#define W5500_SOCK_SYNSENT      0x15
#define W5500_SOCK_ESTABLISHED  0x17
#define W5500_SOCK_CLOSE_WAIT   0x1C
#define W5500_SOCK_UDP          0x22

/* socket state, W5500_SOCK_xxx */
uint8_t w5500_status(uint8_t sock);

/* TCP client: starts a connect (non-blocking). Poll w5500_status():
 * ESTABLISHED = connected, CLOSED = refused / timed out.
 * local_port is ignored (lwIP picks one). */
bool w5500_tcp_connect(uint8_t sock, const uint8_t ip[4], uint16_t port, uint16_t local_port);

/* closes every socket and listener (PC simulator, before a restart) */
void w5500_close_all(void);

/* Subnet broadcast address, e.g. 192.168.1.255 for 192.168.1.x / 255.255.255.0 */
void w5500_broadcast_ip(uint8_t ip[4]);

#endif /* __W5500_H */
