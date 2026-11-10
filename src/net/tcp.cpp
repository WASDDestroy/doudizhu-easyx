/* ============================================================================
 *  tcp.cpp —— winsock 最小封装
 * ========================================================================== */
#include "tcp.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#define IN_BUF_SIZE  4096
#define OUT_BUF_SIZE 16384

struct NetListener {
    SOCKET s;
};

struct NetConn {
    SOCKET s;
    char   in[IN_BUF_SIZE];
    int    in_len;
    char   out[OUT_BUF_SIZE];
    int    out_len;
    int    dead;
};

static char        g_err[256] = "";
static int         g_ref = 0;
static WSADATA     g_wsa;

static void set_err(const char* what)
{
    int e = WSAGetLastError();
    std::snprintf(g_err, sizeof(g_err), "%s (wsa=%d)", what, e);
}

const char* net_last_error(void)
{
    return g_err;
}

int net_init(void)
{
    if (g_ref > 0) {
        ++g_ref;
        return 0;
    }
    if (WSAStartup(MAKEWORD(2, 2), &g_wsa) != 0) {
        set_err("WSAStartup");
        return -1;
    }
    ++g_ref;
    return 0;
}

void net_shutdown(void)
{
    if (g_ref > 0) {
        --g_ref;
        if (g_ref == 0) WSACleanup();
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

    std::memset(&addr, 0, sizeof(addr));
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

    l = (NetListener*)std::calloc(1, sizeof(NetListener));
    if (!l) { closesocket(s); return NULL; }
    l->s = s;
    return l;
}

void net_listener_free(NetListener* l)
{
    if (!l) return;
    closesocket(l->s);
    std::free(l);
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

    nc = (NetConn*)std::calloc(1, sizeof(NetConn));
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

    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    std::snprintf(portstr, sizeof(portstr), "%d", port);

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

    nc = (NetConn*)std::calloc(1, sizeof(NetConn));
    if (!nc) { closesocket(s); return NULL; }
    nc->s = s;
    return nc;
}

intptr_t net_handle(NetConn* c)
{
    if (!c || c->dead) return (intptr_t)INVALID_SOCKET;
    return (intptr_t)c->s;
}

int net_recv_line(NetConn* c, char* buf, int cap)
{
    if (!c || c->dead) return -1;

    for (;;) {
        char* nl = (char*)std::memchr(c->in, '\n', (size_t)c->in_len);
        if (nl) {
            int linelen = (int)(nl - c->in);
            int n = linelen;
            if (n > 0 && c->in[n - 1] == '\r') --n;
            if (n >= cap) return -3;
            std::memcpy(buf, c->in, (size_t)n);
            buf[n] = '\0';
            std::memmove(c->in, c->in + linelen + 1, (size_t)(c->in_len - linelen - 1));
            c->in_len -= linelen + 1;
            return n;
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
            std::memmove(c->out, c->out + r, (size_t)(c->out_len - r));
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

int net_has_pending(NetConn* c)
{
    return (c && !c->dead && c->out_len > 0) ? 1 : 0;
}

int net_send_line(NetConn* c, const char* s)
{
    int n;
    if (!c || c->dead) return -1;

    n = (int)std::strlen(s);
    if (c->out_len + n + 1 > OUT_BUF_SIZE) return -1;

    std::memcpy(c->out + c->out_len, s, (size_t)n);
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
    std::free(c);
}

/* --------------------------------------------------------------- misc */

int net_local_ip(char* buf, int cap)
{
    char host[256];
    struct addrinfo hints, *res = NULL;
    int got = 0;

    if (!buf || cap < 8) return -1;

    if (gethostname(host, (int)sizeof(host)) != 0) return -1;

    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) return -1;

    {
        struct addrinfo* p;
        for (p = res; p; p = p->ai_next) {
            struct sockaddr_in* sin = (struct sockaddr_in*)p->ai_addr;
            unsigned char* a = (unsigned char*)&sin->sin_addr.s_addr;
            if (a[0] == 127) continue;
            std::snprintf(buf, (size_t)cap, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
            got = 1;
            break;
        }
    }
    freeaddrinfo(res);

    if (!got) {
        std::snprintf(buf, (size_t)cap, "127.0.0.1");
    }
    return 0;
}
