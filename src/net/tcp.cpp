/* ============================================================================
 *  tcp.cpp —— winsock 最小封装
 * ========================================================================== */
#include "tcp.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IN_BUF_SIZE      65536
#define NET_OUT_BUF_INIT 16384
#define NET_OUT_BUF_MAX  (4 * 1024 * 1024)

struct NetListener {
    SOCKET s;
};

struct NetConn {
    SOCKET s;
    char   in[IN_BUF_SIZE];
    int    in_pos;
    int    in_len;
    char*  out;
    int    out_len;
    int    out_cap;
    int    dead;
};

struct NetUdp {
    SOCKET s;
};

static char          g_err[256] = "";
static volatile LONG g_ref = 0;

static void set_err(const char* what)
{
    int e = WSAGetLastError();
    snprintf(g_err, sizeof(g_err), "%s (wsa=%d)", what, e);
}

const char* net_last_error(void)
{
    return g_err;
}

int net_init(void)
{
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        set_err("WSAStartup");
        return -1;
    }
    InterlockedIncrement(&g_ref);
    return 0;
}

void net_shutdown(void)
{
    if (InterlockedDecrement(&g_ref) >= 0) {
        WSACleanup();
    } else {
        InterlockedIncrement(&g_ref);
    }
}

/* ------------------------------------------------------------- listener */

NetListener* net_listen(int port)
{
    SOCKET s;
    int    yes = 1;
    struct sockaddr_in addr;
    NetListener* l;

    s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) { set_err("socket"); return NULL; }

    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((u_short)port);

    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        set_err("bind");
        closesocket(s);
        return NULL;
    }
    if (listen(s, 8) == SOCKET_ERROR) {
        set_err("listen");
        closesocket(s);
        return NULL;
    }

    {
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
    }

    l = (NetListener*)calloc(1, sizeof(NetListener));
    if (!l) { closesocket(s); return NULL; }
    l->s = s;
    return l;
}

void net_listener_free(NetListener* l)
{
    if (!l) return;
    closesocket(l->s);
    free(l);
}

intptr_t net_listener_handle(NetListener* l)
{
    return l ? (intptr_t)l->s : (intptr_t)INVALID_SOCKET;
}

NetConn* net_accept(NetListener* l)
{
    SOCKET c;
    NetConn* nc;

    if (!l) return NULL;
    c = accept(l->s, NULL, NULL);
    if (c == INVALID_SOCKET) return NULL;

    {
        u_long nb = 1;
        int    nodelay = 1;
        ioctlsocket(c, FIONBIO, &nb);
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));
    }

    nc = (NetConn*)calloc(1, sizeof(NetConn));
    if (!nc) { closesocket(c); return NULL; }
    nc->s = c;
    return nc;
}

/* ---------------------------------------------------------------- conn */

NetConn* net_connect(const char* host, int port)
{
    SOCKET s;
    struct addrinfo hints, *res = NULL;
    char portstr[16];
    NetConn* nc;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof(portstr), "%d", port);

    if (getaddrinfo(host, portstr, &hints, &res) != 0 || !res) {
        set_err("getaddrinfo");
        return NULL;
    }

    s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == INVALID_SOCKET) {
        set_err("socket");
        freeaddrinfo(res);
        return NULL;
    }

    if (connect(s, res->ai_addr, (int)res->ai_addrlen) == SOCKET_ERROR) {
        set_err("connect");
        closesocket(s);
        freeaddrinfo(res);
        return NULL;
    }
    freeaddrinfo(res);

    {
        u_long nb = 1;
        int    nodelay = 1;
        ioctlsocket(s, FIONBIO, &nb);
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));
    }

    nc = (NetConn*)calloc(1, sizeof(NetConn));
    if (!nc) { closesocket(s); return NULL; }
    nc->s = s;
    return nc;
}

static void write_err_buf(char* err_buf, int err_cap, const char* what, int wsa)
{
    if (!err_buf || err_cap <= 0) return;
    if (wsa != 0) {
        snprintf(err_buf, (size_t)err_cap, "%s (wsa=%d)", what, wsa);
    } else {
        snprintf(err_buf, (size_t)err_cap, "%s", what);
    }
}

static NetConn* begin_connect_sin(const struct sockaddr_in* sin,
                                  char* err_buf, int err_cap)
{
    SOCKET s;
    u_long nb = 1;
    int nodelay = 1;
    int rc;
    NetConn* nc;

    s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        write_err_buf(err_buf, err_cap, "socket", WSAGetLastError());
        return NULL;
    }

    ioctlsocket(s, FIONBIO, &nb);
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));

    rc = connect(s, (const struct sockaddr*)sin, sizeof(*sin));
    if (rc == SOCKET_ERROR) {
        int e = WSAGetLastError();
        if (e != WSAEWOULDBLOCK && e != WSAEALREADY && e != WSAEINVAL) {
            write_err_buf(err_buf, err_cap, "connect", e);
            closesocket(s);
            return NULL;
        }
    }

    nc = (NetConn*)calloc(1, sizeof(NetConn));
    if (!nc) {
        write_err_buf(err_buf, err_cap, "out of memory", 0);
        closesocket(s);
        return NULL;
    }
    nc->s = s;
    return nc;
}

NetConn* net_connect_begin(const char* ipv4, int port)
{
    unsigned long addr_val;
    struct sockaddr_in sin;

    if (!ipv4 || !*ipv4 || port <= 0 || port > 65535) return NULL;
    addr_val = inet_addr(ipv4);
    if (addr_val == INADDR_NONE && strcmp(ipv4, "255.255.255.255") != 0) {
        set_err("inet_addr");
        return NULL;
    }

    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_addr.s_addr = addr_val;
    sin.sin_port = htons((u_short)port);
    return begin_connect_sin(&sin, g_err, (int)sizeof(g_err));
}

NetConn* net_connect_begin_host(const char* host, int port,
                                char* err_buf, int err_cap)
{
    unsigned long addr_val;
    struct sockaddr_in sin;

    if (err_buf && err_cap > 0) err_buf[0] = '\0';
    if (!host || !*host || port <= 0 || port > 65535) {
        write_err_buf(err_buf, err_cap, "invalid address", 0);
        return NULL;
    }

    memset(&sin, 0, sizeof(sin));
    if (strcmp(host, "localhost") == 0) {
        addr_val = inet_addr("127.0.0.1");
    } else {
        addr_val = inet_addr(host);
    }

    if (addr_val != INADDR_NONE || strcmp(host, "255.255.255.255") == 0) {
        sin.sin_family = AF_INET;
        sin.sin_addr.s_addr = addr_val;
        sin.sin_port = htons((u_short)port);
    } else {
        struct addrinfo hints, *res = NULL;
        char portstr[16];
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        snprintf(portstr, sizeof(portstr), "%d", port);

        if (getaddrinfo(host, portstr, &hints, &res) != 0 || !res) {
            write_err_buf(err_buf, err_cap, "getaddrinfo", WSAGetLastError());
            return NULL;
        }
        if (res->ai_addrlen < sizeof(sin)) {
            freeaddrinfo(res);
            write_err_buf(err_buf, err_cap, "getaddrinfo", 0);
            return NULL;
        }
        memcpy(&sin, res->ai_addr, sizeof(sin));
        freeaddrinfo(res);
    }

    return begin_connect_sin(&sin, err_buf, err_cap);
}

int net_connect_check_err(NetConn* c, int* wsa_err_out)
{
    int err = 0;
    socklen_t len = (socklen_t)sizeof(err);
    if (wsa_err_out) *wsa_err_out = 0;
    if (!c || c->dead) return -1;
    if (getsockopt(c->s, SOL_SOCKET, SO_ERROR, (char*)&err, &len) != 0) {
        if (wsa_err_out) *wsa_err_out = WSAGetLastError();
        c->dead = 1;
        return -1;
    }
    if (err != 0) {
        if (wsa_err_out) *wsa_err_out = err;
        c->dead = 1;
        return -1;
    }
    return 1;
}

int net_connect_check(NetConn* c)
{
    return net_connect_check_err(c, NULL);
}

intptr_t net_handle(NetConn* c)
{
    if (!c || c->dead) return (intptr_t)INVALID_SOCKET;
    return (intptr_t)c->s;
}

int net_recv_line(NetConn* c, char* buf, int cap)
{
    if (!c || c->dead || !buf || cap <= 0) return -1;

    for (;;) {
        int avail = c->in_len - c->in_pos;
        char* nl = (avail > 0) ? (char*)memchr(c->in + c->in_pos, '\n', (size_t)avail) : NULL;
        if (nl) {
            int linelen = (int)(nl - (c->in + c->in_pos));
            int n = linelen;
            if (n > 0 && c->in[c->in_pos + n - 1] == '\r') --n;
            if (n >= cap) return -3;
            memcpy(buf, c->in + c->in_pos, (size_t)n);
            buf[n] = '\0';
            c->in_pos += linelen + 1;
            if (c->in_pos >= c->in_len) {
                c->in_pos = 0;
                c->in_len = 0;
            }
            return n;
        }
        if (avail >= cap + 2) return -3;   /* 超过单行上限仍无换行 */

        if (c->in_pos > 0 && c->in_len >= IN_BUF_SIZE - 1) {
            if (avail > 0) memmove(c->in, c->in + c->in_pos, (size_t)avail);
            c->in_len = avail;
            c->in_pos = 0;
        }
        if (c->in_len >= IN_BUF_SIZE - 1) return -3;   /* 塞满还没换行 */

        {
            int r = recv(c->s, c->in + c->in_len, IN_BUF_SIZE - 1 - c->in_len, 0);
            if (r > 0) {
                c->in_len += r;
                continue;
            }
            if (r == 0) { c->dead = 1; return -1; }
            if (WSAGetLastError() == WSAEWOULDBLOCK) return 0;
            c->dead = 1;
            return -2;
        }
    }
}

int net_send_pending(NetConn* c)
{
    if (!c || c->dead) return -1;
    while (c->out_len > 0) {
        int r = send(c->s, c->out, c->out_len, 0);
        if (r > 0) {
            memmove(c->out, c->out + r, (size_t)(c->out_len - r));
            c->out_len -= r;
            continue;
        }
        if (r == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
            return c->out_len;
        }
        c->dead = 1;
        return -1;
    }
    return 0;
}

int net_out_pending_bytes(NetConn* c)
{
    return (c && !c->dead && c->out_len > 0) ? c->out_len : 0;
}

int net_has_pending(NetConn* c)
{
    return (c && !c->dead && c->out_len > 0) ? 1 : 0;
}

int net_has_input(NetConn* c)
{
    return (c && !c->dead && c->in_len > c->in_pos) ? 1 : 0;
}

int net_send_line(NetConn* c, const char* s)
{
    int n;
    int need;
    if (!c || c->dead || !s) return -1;

    n = (int)strlen(s);
    need = c->out_len + n + 1;
    if (need > c->out_cap) {
        int new_cap;
        char* nb;
        if (need > NET_OUT_BUF_MAX) {
            if (net_send_pending(c) < 0) return -1;
            need = c->out_len + n + 1;
            if (need > NET_OUT_BUF_MAX) return -1;
        }
        new_cap = (c->out_cap > 0) ? c->out_cap : NET_OUT_BUF_INIT;
        while (new_cap < need) {
            if (new_cap >= NET_OUT_BUF_MAX / 2) {
                new_cap = NET_OUT_BUF_MAX;
                break;
            }
            new_cap *= 2;
        }
        if (new_cap < need) return -1;
        nb = (char*)realloc(c->out, (size_t)new_cap);
        if (!nb) return -1;
        c->out = nb;
        c->out_cap = new_cap;
    }

    memcpy(c->out + c->out_len, s, (size_t)n);
    c->out_len += n;
    c->out[c->out_len++] = '\n';

    if (net_send_pending(c) < 0) return -1;
    return 0;
}

void net_close(NetConn* c)
{
    if (!c) return;
    if (!c->dead && c->s != INVALID_SOCKET) {
        shutdown(c->s, SD_BOTH);
        closesocket(c->s);
    }
    c->s = INVALID_SOCKET;
    c->dead = 1;
    free(c->out);
    c->out = NULL;
    c->out_len = 0;
    c->out_cap = 0;
    free(c);
}

/* --------------------------------------------------------------- misc */

int net_local_ip(char* buf, int cap)
{
    char host[256];
    struct addrinfo hints, *res = NULL;
    int got = 0;

    if (!buf || cap < 8) return -1;

    if (gethostname(host, (int)sizeof(host)) != 0) return -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) return -1;

    {
        struct addrinfo* p;
        for (p = res; p; p = p->ai_next) {
            struct sockaddr_in* sin = (struct sockaddr_in*)p->ai_addr;
            unsigned char* a = (unsigned char*)&sin->sin_addr.s_addr;
            if (a[0] == 127) continue;
            snprintf(buf, (size_t)cap, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
            got = 1;
            break;
        }
    }
    freeaddrinfo(res);

    if (!got) {
        snprintf(buf, (size_t)cap, "127.0.0.1");
    }
    return 0;
}

/* ------------------------------------------------------------------ udp */

NetUdp* net_udp_open(int port, int enable_broadcast)
{
    SOCKET s;
    struct sockaddr_in addr;
    DWORD off = 0;
    DWORD bytes = 0;
    u_long nb = 1;
    NetUdp* u;

    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        set_err("udp socket");
        return NULL;
    }

    WSAIoctl(s, SIO_UDP_CONNRESET, &off, sizeof(off), NULL, 0, &bytes, NULL, NULL);

    if (port > 0) {
        int yes = 1;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
    }

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = (port > 0) ? htons((u_short)port) : 0;

    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        set_err("udp bind");
        closesocket(s);
        return NULL;
    }

    if (enable_broadcast) {
        int bcast = 1;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char*)&bcast, sizeof(bcast));
    }

    ioctlsocket(s, FIONBIO, &nb);

    u = (NetUdp*)calloc(1, sizeof(NetUdp));
    if (!u) { closesocket(s); return NULL; }
    u->s = s;
    return u;
}

void net_udp_close(NetUdp* u)
{
    if (!u) return;
    if (u->s != INVALID_SOCKET) {
        closesocket(u->s);
        u->s = INVALID_SOCKET;
    }
    free(u);
}

intptr_t net_udp_handle(NetUdp* u)
{
    return (u && u->s != INVALID_SOCKET) ? (intptr_t)u->s : (intptr_t)INVALID_SOCKET;
}

int net_udp_send(NetUdp* u, const char* ipv4, int port, const char* data, int len)
{
    unsigned long addr_val;
    struct sockaddr_in dst;
    int sent;

    if (!u || u->s == INVALID_SOCKET || !ipv4 || port <= 0 || port > 65535 ||
        !data || len <= 0) {
        return -1;
    }

    if (strcmp(ipv4, "255.255.255.255") == 0) {
        addr_val = INADDR_BROADCAST;
    } else {
        addr_val = inet_addr(ipv4);
        if (addr_val == INADDR_NONE) return -1;
    }

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = addr_val;
    dst.sin_port = htons((u_short)port);

    sent = sendto(u->s, data, len, 0, (struct sockaddr*)&dst, sizeof(dst));
    return (sent == len) ? 0 : -1;
}

int net_udp_recv(NetUdp* u, char* buf, int cap, char* ip_out, int ip_cap, int* port_out)
{
    struct sockaddr_in from;
    int fromlen = (int)sizeof(from);
    int r;

    if (!u || u->s == INVALID_SOCKET || !buf || cap < 2) return -1;

    memset(&from, 0, sizeof(from));
    r = recvfrom(u->s, buf, cap - 1, 0, (struct sockaddr*)&from, &fromlen);
    if (r == SOCKET_ERROR) {
        int e = WSAGetLastError();
        if (e == WSAEWOULDBLOCK || e == WSAECONNRESET || e == WSAEMSGSIZE) return 0;
        return -1;
    }
    if (r < 0) return -1;

    buf[r] = '\0';
    if (ip_out && ip_cap >= 16) {
        unsigned char* a = (unsigned char*)&from.sin_addr.s_addr;
        snprintf(ip_out, (size_t)ip_cap, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
    }
    if (port_out) *port_out = (int)ntohs(from.sin_port);
    return r;
}

int net_local_ifaces(NetLocalIface* out, int cap)
{
    SOCKET s;
    INTERFACE_INFO list[32];
    DWORD bytes = 0;
    int total, count = 0, i;

    if (!out || cap <= 0) return 0;

    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;

    if (WSAIoctl(s, SIO_GET_INTERFACE_LIST, NULL, 0, list, sizeof(list),
                 &bytes, NULL, NULL) == SOCKET_ERROR) {
        closesocket(s);
        return 0;
    }
    closesocket(s);

    total = (int)(bytes / sizeof(INTERFACE_INFO));
    for (i = 0; i < total && count < cap; ++i) {
        const struct sockaddr_in* addr = (const struct sockaddr_in*)&list[i].iiAddress;
        const struct sockaddr_in* mask_in = (const struct sockaddr_in*)&list[i].iiNetmask;
        uint32_t ip, mask, bcast;

        if (!(list[i].iiFlags & IFF_UP)) continue;
        if (addr->sin_family != AF_INET) continue;

        ip = ntohl(addr->sin_addr.s_addr);
        if (ip == 0) continue;

        mask = (mask_in->sin_family == AF_INET) ? ntohl(mask_in->sin_addr.s_addr) : 0;
        bcast = (mask != 0) ? ((ip & mask) | (~mask)) : 0xFFFFFFFFu;

        out[count].ip = ip;
        out[count].mask = mask;
        out[count].bcast = bcast;
        out[count].is_loopback =
            ((list[i].iiFlags & IFF_LOOPBACK) || ((ip >> 24) == 127)) ? 1 : 0;
        ++count;
    }
    return count;
}
