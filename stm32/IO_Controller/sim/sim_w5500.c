/* PC simulator: w5500.h on Windows sockets, bound to 127.0.0.1 only.
 * Port 80 -> 8080 and 502 -> 1502 (low ports are often taken on a PC);
 * every other port is used as is. Same socket states as the chip, so the
 * firmware's protocol code runs unchanged. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <string.h>
#include "w5500.h"

#define SOCK_SYNSENT 0x15

typedef enum { M_NONE = 0, M_TCPS, M_TCPC, M_UDP } mode_t_;

typedef struct
{
    mode_t_  mode;
    uint16_t port;
    SOCKET   conn;          /* TCP connection or UDP socket */
    bool     connecting;
    bool     peer_closed;
} sk_t;

typedef struct
{
    uint16_t port;
    SOCKET   ls;
} listener_t;

static sk_t           s_sk[W5500_SOCKETS];
static listener_t     s_lst[W5500_SOCKETS];
static w5500_config_t s_cfg;
static bool           s_started;

uint16_t sim_port(uint16_t p)
{
    return (p == 80) ? 8080 : (p == 502) ? 1502 : p;
}

static void nonblock(SOCKET s)
{
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
}

static struct sockaddr_in addr_of(const uint8_t ip[4], uint16_t port)
{
    struct sockaddr_in a;

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    memcpy(&a.sin_addr, ip, 4);
    return a;
}

static const uint8_t s_lo[4] = { 127, 0, 0, 1 };

static void conn_close(sk_t *k)
{
    if (k->conn != INVALID_SOCKET)
    {
        closesocket(k->conn);
        k->conn = INVALID_SOCKET;
    }
    k->connecting = false;
    k->peer_closed = false;
}

void sim_w5500_shutdown(void)
{
    for (int i = 0; i < W5500_SOCKETS; i++)
    {
        conn_close(&s_sk[i]);
        if (s_lst[i].ls != INVALID_SOCKET && s_lst[i].ls != 0)
        {
            closesocket(s_lst[i].ls);
        }
        s_lst[i].ls = INVALID_SOCKET;
        s_lst[i].port = 0;
    }
}

bool w5500_init(const w5500_config_t *cfg)
{
    s_cfg = *cfg;
    if (!s_started)
    {
        for (int i = 0; i < W5500_SOCKETS; i++)
        {
            s_sk[i].conn = INVALID_SOCKET;
            s_lst[i].ls = INVALID_SOCKET;
        }
        s_started = true;
    }
    return true;
}

bool w5500_link_up(void)
{
    return true;
}

static SOCKET listener(uint16_t port)
{
    struct sockaddr_in a;
    SOCKET s;
    int i;

    for (i = 0; i < W5500_SOCKETS; i++)
    {
        if (s_lst[i].port == port && s_lst[i].ls != INVALID_SOCKET)
        {
            return s_lst[i].ls;
        }
    }
    for (i = 0; i < W5500_SOCKETS && s_lst[i].ls != INVALID_SOCKET; i++)
    {
    }
    if (i == W5500_SOCKETS)
    {
        return INVALID_SOCKET;
    }
    s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    a = addr_of(s_lo, sim_port(port));
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(s, 4) != 0)
    {
        printf("[sim] cannot listen on TCP %u\n", sim_port(port));
        closesocket(s);
        return INVALID_SOCKET;
    }
    nonblock(s);
    s_lst[i].port = port;
    s_lst[i].ls = s;
    printf("[sim] TCP server port %u listening on 127.0.0.1:%u\n", port, sim_port(port));
    return s;
}

void w5500_serve(uint8_t sock, uint16_t port)
{
    sk_t *k = &s_sk[sock];
    SOCKET ls, c;

    if (k->mode != M_TCPS || k->port != port)
    {
        conn_close(k);
        k->mode = M_TCPS;
        k->port = port;
    }
    if (k->conn != INVALID_SOCKET)
    {
        return;
    }
    ls = listener(port);
    if (ls == INVALID_SOCKET)
    {
        return;
    }
    c = accept(ls, NULL, NULL);
    if (c != INVALID_SOCKET)
    {
        BOOL nd = TRUE;
        nonblock(c);
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char *)&nd, sizeof(nd));
        k->conn = c;
        k->peer_closed = false;
    }
}

static void peek_closed(sk_t *k)
{
    char b;
    int r;

    if (k->conn == INVALID_SOCKET || k->peer_closed || k->connecting)
    {
        return;
    }
    r = recv(k->conn, &b, 1, MSG_PEEK);
    if (r == 0 || (r < 0 && WSAGetLastError() != WSAEWOULDBLOCK))
    {
        k->peer_closed = true;
    }
}

uint8_t w5500_status(uint8_t sock)
{
    sk_t *k = &s_sk[sock];

    switch (k->mode)
    {
        case M_TCPS:
            if (k->conn == INVALID_SOCKET)
            {
                return W5500_SOCK_LISTEN;
            }
            peek_closed(k);
            return k->peer_closed ? W5500_SOCK_CLOSE_WAIT : W5500_SOCK_ESTABLISHED;

        case M_TCPC:
            if (k->conn == INVALID_SOCKET)
            {
                return W5500_SOCK_CLOSED;
            }
            if (k->connecting)
            {
                fd_set w, e;
                struct timeval tv = { 0, 0 };
                FD_ZERO(&w);
                FD_ZERO(&e);
                FD_SET(k->conn, &w);
                FD_SET(k->conn, &e);
                if (select(0, NULL, &w, &e, &tv) > 0)
                {
                    if (FD_ISSET(k->conn, &e))
                    {
                        conn_close(k);
                        return W5500_SOCK_CLOSED;
                    }
                    k->connecting = false;
                    return W5500_SOCK_ESTABLISHED;
                }
                return SOCK_SYNSENT;
            }
            peek_closed(k);
            return k->peer_closed ? W5500_SOCK_CLOSE_WAIT : W5500_SOCK_ESTABLISHED;

        case M_UDP:
            return (k->conn != INVALID_SOCKET) ? W5500_SOCK_UDP : W5500_SOCK_CLOSED;

        default:
            return W5500_SOCK_CLOSED;
    }
}

bool w5500_connected(uint8_t sock)
{
    return w5500_status(sock) == W5500_SOCK_ESTABLISHED;
}

uint16_t w5500_recv(uint8_t sock, uint8_t *buf, uint16_t max)
{
    sk_t *k = &s_sk[sock];
    int r;

    if (k->conn == INVALID_SOCKET || k->mode == M_UDP || k->connecting || max == 0)
    {
        return 0;
    }
    r = recv(k->conn, (char *)buf, max, 0);
    if (r > 0)
    {
        return (uint16_t)r;
    }
    if (r == 0 || WSAGetLastError() != WSAEWOULDBLOCK)
    {
        k->peer_closed = true;
    }
    return 0;
}

bool w5500_send(uint8_t sock, const uint8_t *buf, uint16_t len)
{
    sk_t *k = &s_sk[sock];
    DWORD start = GetTickCount();

    if (k->conn == INVALID_SOCKET || k->mode == M_UDP || k->connecting)
    {
        return false;
    }
    while (len > 0)
    {
        int r = send(k->conn, (const char *)buf, len, 0);
        if (r > 0)
        {
            buf += r;
            len = (uint16_t)(len - r);
        }
        else if (WSAGetLastError() != WSAEWOULDBLOCK || GetTickCount() - start > 2000)
        {
            printf("[sim] send on socket %u failed (err %d, %u bytes left)\n", sock, WSAGetLastError(), len);
            return false;
        }
        else
        {
            Sleep(1);
        }
    }
    return true;
}

void w5500_disconnect(uint8_t sock)
{
    sk_t *k = &s_sk[sock];

    if (k->conn != INVALID_SOCKET)
    {
        shutdown(k->conn, SD_SEND);
    }
    conn_close(k);
}

void w5500_close(uint8_t sock)
{
    sk_t *k = &s_sk[sock];

    conn_close(k);
    if (k->mode == M_UDP)
    {
        k->mode = M_NONE;
    }
}

bool w5500_tcp_connect(uint8_t sock, const uint8_t ip[4], uint16_t port, uint16_t local_port)
{
    sk_t *k = &s_sk[sock];
    struct sockaddr_in a = addr_of(ip, port);
    SOCKET s;

    (void)local_port;
    conn_close(k);
    k->mode = M_TCPC;
    s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    nonblock(s);
    if (connect(s, (struct sockaddr *)&a, sizeof(a)) != 0 && WSAGetLastError() != WSAEWOULDBLOCK)
    {
        closesocket(s);
        return false;
    }
    k->conn = s;
    k->connecting = true;
    return true;
}

/* ---- UDP ---- */

void w5500_udp_serve(uint8_t sock, uint16_t port)
{
    sk_t *k = &s_sk[sock];
    struct sockaddr_in a;
    BOOL on = TRUE;
    SOCKET s;

    if (k->mode == M_UDP && k->port == port && k->conn != INVALID_SOCKET)
    {
        return;
    }
    conn_close(k);
    k->mode = M_UDP;
    k->port = port;
    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof(on));
    a = addr_of(s_lo, port);
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0)
    {
        printf("[sim] cannot bind UDP %u\n", port);
        closesocket(s);
        return;
    }
    nonblock(s);
    k->conn = s;
    printf("[sim] UDP socket %u on 127.0.0.1:%u\n", sock, port);
}

uint16_t w5500_udp_recv(uint8_t sock, uint8_t *buf, uint16_t max, uint8_t ip[4], uint16_t *port)
{
    sk_t *k = &s_sk[sock];
    static char tmp[2048];
    struct sockaddr_in from;
    int fl = sizeof(from), r;

    if (k->mode != M_UDP || k->conn == INVALID_SOCKET)
    {
        return 0;
    }
    r = recvfrom(k->conn, tmp, sizeof(tmp), 0, (struct sockaddr *)&from, &fl);
    if (r <= 0 || r > max)
    {
        return 0;       /* nothing, or longer than max: dropped like the driver does */
    }
    memcpy(buf, tmp, (size_t)r);
    memcpy(ip, &from.sin_addr, 4);
    *port = ntohs(from.sin_port);
    return (uint16_t)r;
}

bool w5500_udp_send(uint8_t sock, const uint8_t ip[4], uint16_t port, const uint8_t *buf, uint16_t len)
{
    sk_t *k = &s_sk[sock];
    struct sockaddr_in a = addr_of(ip, port);

    if (k->mode != M_UDP || k->conn == INVALID_SOCKET)
    {
        return false;
    }
    return sendto(k->conn, (const char *)buf, len, 0, (struct sockaddr *)&a, sizeof(a)) == len;
}

void w5500_broadcast_ip(uint8_t ip[4])
{
    for (int i = 0; i < 4; i++)
    {
        ip[i] = (uint8_t)(s_cfg.ip[i] | (uint8_t)~s_cfg.subnet[i]);
    }
}
