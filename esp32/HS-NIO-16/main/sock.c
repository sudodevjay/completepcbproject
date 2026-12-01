/**
  ******************************************************************************
  * @file    sock.c
  * @brief   The w5500.h socket API on non-blocking BSD sockets (lwIP on the
  *          ESP32; Winsock in the PC simulator, sim/). The Ethernet start is
  *          in eth.c.
  *
  * Everything here is called from the one main loop task.
  ******************************************************************************
  */
#include "w5500.h"
#include <string.h>
#include <errno.h>
#include "lwip/sockets.h"
#include "lwip/inet.h"

#define SEND_TIMEOUT_MS   2000
#define LISTEN_BACKLOG    4

/* the PC simulator moves low ports (80 -> 8080) and binds to 127.0.0.1 */
#ifndef SOCK_PORT
#define SOCK_PORT(p)      (p)
#endif
#ifndef SOCK_BIND_ADDR
#define SOCK_BIND_ADDR    INADDR_ANY
#endif

/* ======================================================================= sockets */

typedef enum { K_NONE = 0, K_SERVER, K_CLIENT, K_UDP } kind_t;

typedef struct
{
    kind_t   kind;
    uint16_t port;
    int      fd;            /* connection (TCP) or the socket (UDP), -1 = none */
    uint8_t  st;            /* W5500_SOCK_xxx while fd >= 0 */
} sk_t;

typedef struct
{
    uint16_t port;
    int      fd;
} listener_t;

static sk_t       s_sk[W5500_SOCKETS];
static listener_t s_ls[W5500_SOCKETS];
static bool       s_init;

static void sock_table_init(void)
{
    if (!s_init)
    {
        for (uint8_t i = 0; i < W5500_SOCKETS; i++)
        {
            s_sk[i].fd = -1;
            s_ls[i].fd = -1;
        }
        s_init = true;
    }
}

static void nonblock(int fd)
{
    int fl = fcntl(fd, F_GETFL, 0);
    (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static void drop(sk_t *k, bool reset)
{
    if (k->fd >= 0)
    {
        if (reset)
        {
            struct linger lg = { .l_onoff = 1, .l_linger = 0 };
            (void)setsockopt(k->fd, SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
        }
        close(k->fd);
        k->fd = -1;
    }
    k->st = W5500_SOCK_CLOSED;
}

/* one listening socket per port, shared by the w5500 sockets serving it */
static int listener(uint16_t port)
{
    struct sockaddr_in a;
    int fd, one = 1;
    uint8_t free_i = W5500_SOCKETS;

    for (uint8_t i = 0; i < W5500_SOCKETS; i++)
    {
        if (s_ls[i].fd >= 0 && s_ls[i].port == port)
        {
            return s_ls[i].fd;
        }
        if (s_ls[i].fd < 0 && free_i == W5500_SOCKETS)
        {
            free_i = i;
        }
    }
    if (free_i == W5500_SOCKETS)
    {
        return -1;
    }

    fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0)
    {
        return -1;
    }
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(SOCK_PORT(port));
    a.sin_addr.s_addr = htonl(SOCK_BIND_ADDR);
    if (bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(fd, LISTEN_BACKLOG) != 0)
    {
        close(fd);
        return -1;
    }
    nonblock(fd);
    s_ls[free_i].fd = fd;
    s_ls[free_i].port = port;
    return fd;
}

static void use(sk_t *k, kind_t kind, uint16_t port)
{
    if (k->kind != kind || k->port != port)
    {
        drop(k, true);
        k->kind = kind;
        k->port = port;
    }
}

void w5500_serve(uint8_t sock, uint16_t port)
{
    sk_t *k;
    int lfd, fd, one = 1;

    sock_table_init();
    if (sock >= W5500_SOCKETS)
    {
        return;
    }
    k = &s_sk[sock];
    use(k, K_SERVER, port);

    if (k->fd >= 0)
    {
        if (k->st == W5500_SOCK_CLOSE_WAIT)
        {
            drop(k, false);             /* peer finished: close our side too */
        }
        return;
    }
    lfd = listener(port);
    if (lfd < 0)
    {
        return;
    }
    fd = accept(lfd, NULL, NULL);
    if (fd >= 0)
    {
        nonblock(fd);
        (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        k->fd = fd;
        k->st = W5500_SOCK_ESTABLISHED;
    }
}

uint8_t w5500_status(uint8_t sock)
{
    sk_t *k;

    sock_table_init();
    if (sock >= W5500_SOCKETS)
    {
        return W5500_SOCK_CLOSED;
    }
    k = &s_sk[sock];

    switch (k->kind)
    {
        case K_SERVER:
            if (k->fd >= 0)
            {
                return k->st;
            }
            for (uint8_t i = 0; i < W5500_SOCKETS; i++)
            {
                if (s_ls[i].fd >= 0 && s_ls[i].port == k->port)
                {
                    return W5500_SOCK_LISTEN;
                }
            }
            return W5500_SOCK_CLOSED;

        case K_CLIENT:
            if (k->fd >= 0 && k->st == W5500_SOCK_SYNSENT)
            {
                fd_set w;
                struct timeval tv = { 0, 0 };

                FD_ZERO(&w);
                FD_SET(k->fd, &w);
                if (select(k->fd + 1, NULL, &w, NULL, &tv) > 0)
                {
                    int err = 0;
                    socklen_t len = sizeof(err);
                    (void)getsockopt(k->fd, SOL_SOCKET, SO_ERROR, &err, &len);
                    if (err == 0)
                    {
                        int one = 1;
                        (void)setsockopt(k->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
                        k->st = W5500_SOCK_ESTABLISHED;
                    }
                    else
                    {
                        drop(k, true);
                    }
                }
            }
            return (k->fd >= 0) ? k->st : W5500_SOCK_CLOSED;

        case K_UDP:
            return (k->fd >= 0) ? W5500_SOCK_UDP : W5500_SOCK_CLOSED;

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
    sk_t *k;
    int n;

    sock_table_init();
    if (sock >= W5500_SOCKETS)
    {
        return 0;
    }
    k = &s_sk[sock];
    if (k->fd < 0 || (k->st != W5500_SOCK_ESTABLISHED && k->st != W5500_SOCK_CLOSE_WAIT))
    {
        return 0;
    }
    n = recv(k->fd, buf, max, MSG_DONTWAIT);
    if (n > 0)
    {
        return (uint16_t)n;
    }
    if (n == 0)
    {
        k->st = W5500_SOCK_CLOSE_WAIT;      /* peer sent FIN */
    }
    else if (errno != EAGAIN && errno != EWOULDBLOCK)
    {
        drop(k, true);
    }
    return 0;
}

bool w5500_send(uint8_t sock, const uint8_t *buf, uint32_t len)
{
    sk_t *k;
    uint32_t start = millis();

    sock_table_init();
    if (sock >= W5500_SOCKETS)
    {
        return false;
    }
    k = &s_sk[sock];
    if (k->fd < 0 || k->kind == K_UDP)
    {
        return false;
    }
    while (len > 0)
    {
        int n = send(k->fd, buf, len, MSG_DONTWAIT);

        if (n > 0)
        {
            buf += n;
            len -= (uint32_t)n;
            continue;
        }
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
        {
            drop(k, true);
            return false;
        }
        if ((millis() - start) >= SEND_TIMEOUT_MS)
        {
            return false;
        }
        {
            fd_set w;
            struct timeval tv = { 0, 20000 };
            FD_ZERO(&w);
            FD_SET(k->fd, &w);
            (void)select(k->fd + 1, NULL, &w, NULL, &tv);
        }
    }
    return true;
}

void w5500_disconnect(uint8_t sock)
{
    sock_table_init();
    if (sock < W5500_SOCKETS)
    {
        sk_t *k = &s_sk[sock];
        if (k->fd >= 0 && k->kind != K_UDP)
        {
            (void)shutdown(k->fd, SHUT_WR);
        }
        drop(k, false);
    }
}

void w5500_close(uint8_t sock)
{
    sock_table_init();
    if (sock < W5500_SOCKETS)
    {
        drop(&s_sk[sock], s_sk[sock].kind != K_UDP);
    }
}

bool w5500_tcp_connect(uint8_t sock, const uint8_t ip[4], uint16_t port, uint16_t local_port)
{
    sk_t *k;
    struct sockaddr_in a;
    int fd;

    (void)local_port;
    sock_table_init();
    if (sock >= W5500_SOCKETS)
    {
        return false;
    }
    k = &s_sk[sock];
    drop(k, true);
    k->kind = K_CLIENT;
    k->port = port;

    fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0)
    {
        return false;
    }
    nonblock(fd);
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    memcpy(&a.sin_addr.s_addr, ip, 4);
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0)
    {
        k->st = W5500_SOCK_ESTABLISHED;
    }
    else if (errno == EINPROGRESS)
    {
        k->st = W5500_SOCK_SYNSENT;
    }
    else
    {
        close(fd);
        return false;
    }
    k->fd = fd;
    return true;
}

/* ---- UDP ------------------------------------------------------------------------ */

void w5500_udp_serve(uint8_t sock, uint16_t port)
{
    sk_t *k;
    struct sockaddr_in a;
    int fd, one = 1;

    sock_table_init();
    if (sock >= W5500_SOCKETS)
    {
        return;
    }
    k = &s_sk[sock];
    use(k, K_UDP, port);
    if (k->fd >= 0)
    {
        return;
    }
    fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0)
    {
        return;
    }
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    (void)setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(SOCK_PORT(port));
    a.sin_addr.s_addr = htonl(SOCK_BIND_ADDR);
    if (bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0)
    {
        close(fd);
        return;
    }
    nonblock(fd);
    k->fd = fd;
    k->st = W5500_SOCK_UDP;
}

uint16_t w5500_udp_recv(uint8_t sock, uint8_t *buf, uint16_t max, uint8_t ip[4], uint16_t *port)
{
    sk_t *k;
    struct sockaddr_in from;
    socklen_t flen = sizeof(from);
    int n;

    sock_table_init();
    if (sock >= W5500_SOCKETS)
    {
        return 0;
    }
    k = &s_sk[sock];
    if (k->kind != K_UDP || k->fd < 0)
    {
        return 0;
    }
    n = recvfrom(k->fd, buf, max, MSG_DONTWAIT, (struct sockaddr *)&from, &flen);
    if (n <= 0)
    {
        return 0;
    }
    memcpy(ip, &from.sin_addr.s_addr, 4);
    *port = ntohs(from.sin_port);
    return (uint16_t)n;
}

bool w5500_udp_send(uint8_t sock, const uint8_t ip[4], uint16_t port, const uint8_t *buf, uint16_t len)
{
    sk_t *k;
    struct sockaddr_in a;

    sock_table_init();
    if (sock >= W5500_SOCKETS)
    {
        return false;
    }
    k = &s_sk[sock];
    if (k->kind != K_UDP || k->fd < 0)
    {
        return false;
    }
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    memcpy(&a.sin_addr.s_addr, ip, 4);
    return sendto(k->fd, buf, len, 0, (struct sockaddr *)&a, sizeof(a)) == (int)len;
}

void w5500_close_all(void)
{
    sock_table_init();
    for (uint8_t i = 0; i < W5500_SOCKETS; i++)
    {
        drop(&s_sk[i], true);
        if (s_ls[i].fd >= 0)
        {
            close(s_ls[i].fd);
            s_ls[i].fd = -1;
        }
    }
}
