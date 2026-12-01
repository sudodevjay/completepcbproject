/* PC simulator: the BSD calls sock.c uses, on Winsock.
 * sock.c is compiled unchanged; the differences are bridged here. */
#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdint.h>
#include <errno.h>

/* Winsock reports "would block" (also a connect in progress) as WSAEWOULDBLOCK */
static inline int sim_sock_errno(void)
{
    int e = WSAGetLastError();
    return (e == WSAEWOULDBLOCK || e == WSAEINPROGRESS) ? EWOULDBLOCK : e;
}
#undef errno
#define errno sim_sock_errno()
#undef EINPROGRESS
#define EINPROGRESS EWOULDBLOCK

#define close(s)        closesocket((SOCKET)(s))
#define SHUT_WR         SD_SEND
#define MSG_DONTWAIT    0           /* every socket is non-blocking already */
#define F_GETFL         3
#define F_SETFL         4
#define O_NONBLOCK      0x4000
static inline int fcntl(int fd, int cmd, int v)
{
    u_long on = 1;
    if (cmd == F_SETFL && (v & O_NONBLOCK))
    {
        return ioctlsocket((SOCKET)fd, FIONBIO, &on);
    }
    return 0;
}

/* sock.c: port 80 -> 8080, 502 -> 1502 (low ports are often taken on a PC);
 * everything on 127.0.0.1 */
uint16_t sim_port(uint16_t p);
#define SOCK_PORT(p)    sim_port(p)
#define SOCK_BIND_ADDR  INADDR_LOOPBACK
