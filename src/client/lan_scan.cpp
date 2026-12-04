/* ============================================================================
 *  lan_scan.cpp —— 局域网房间扫描器（UDP 广播 + 非阻塞 TCP PROBE 探测）
 *
 *  线程模型：
 *    - 调用 ddz_lan_scanner_start 后起一个后台线程扫描指定端口（如 9527）。
 *    - 主线程每帧轮询 running / elapsed_ms / results，绝不跨线程回调。
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "ddz_client.h"
#include "tcp.h"
#include "res_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCAN_BATCH_SIZE     52
#define SCAN_MAX_TARGETS    1040
#define SCAN_MAX_LOCAL_IPS  16
#define SCAN_MAX_BCASTS     32
#define SCAN_MAX_PREFIXES   4

enum {
    SLOT_IDLE       = 0,
    SLOT_CONNECTING = 1,
    SLOT_PROBING    = 2
};

typedef struct {
    NetConn* conn;
    int      state;
    char     ip[64];
} ScanSlot;

struct DdzLanScanner {
    CRITICAL_SECTION mu;
    HANDLE           th;
    volatile LONG    cancel;
    volatile LONG    running;
    int              port;
    int              timeout_ms;
    DWORD            start_tick;
    DWORD            end_tick;
    DdzLanRoom       rooms[DDZ_LAN_SCAN_MAX_ROOMS];
    int              room_count;
};

static char* scan_next_tok(char** p)
{
    char* s = *p;
    char* start;

    while (*s == ' ' || *s == '\t') ++s;
    if (!*s) { *p = s; return NULL; }

    start = s;
    while (*s && *s != ' ' && *s != '\t') ++s;
    if (*s) { *s = '\0'; ++s; }
    *p = s;
    return start;
}

static int scan_parse_int(const char* tok, int* out)
{
    char* end = NULL;
    long v;
    if (!tok || !*tok) return 0;
    v = strtol(tok, &end, 10);
    if (!end || *end != '\0') return 0;
    *out = (int)v;
    return 1;
}

static void format_ipv4(uint32_t ip, char* buf, int cap)
{
    snprintf(buf, (size_t)cap, "%u.%u.%u.%u",
             (unsigned)((ip >> 24) & 0xFFu),
             (unsigned)((ip >> 16) & 0xFFu),
             (unsigned)((ip >> 8) & 0xFFu),
             (unsigned)(ip & 0xFFu));
}

static int private_ip_rank(uint32_t ip)
{
    unsigned a = (ip >> 24) & 0xFFu;
    unsigned b = (ip >> 16) & 0xFFu;
    if (a == 192u && b == 168u) return 3;
    if (a == 10u) return 2;
    if (a == 172u && b >= 16u && b <= 31u) return 1;
    return 0;
}

static int parse_room_line(const char* line, const char* peer_ip,
                           int expected_port, DdzLanRoom* out)
{
    char buf[DDZ_LINE_MAX + 1];
    char* p;
    char* cmd;
    char* nick;
    char* policy_tok;
    int ver, port, phase, occupied, max_seats, bots;
    int res_policy = DDZ_RES_POLICY_NONE;
    int len;

    if (!line || !peer_ip || !*peer_ip || !out) return 0;

    strncpy(buf, line, DDZ_LINE_MAX);
    buf[DDZ_LINE_MAX] = '\0';
    len = (int)strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' ||
                       buf[len - 1] == ' ' || buf[len - 1] == '\t')) {
        buf[--len] = '\0';
    }

    p = buf;
    cmd = scan_next_tok(&p);
    if (!cmd || strcmp(cmd, "ROOM") != 0) return 0;

    if (!scan_parse_int(scan_next_tok(&p), &ver)) return 0;
    if (!scan_parse_int(scan_next_tok(&p), &port)) return 0;
    if (!scan_parse_int(scan_next_tok(&p), &phase)) return 0;
    if (!scan_parse_int(scan_next_tok(&p), &occupied)) return 0;
    if (!scan_parse_int(scan_next_tok(&p), &max_seats)) return 0;
    if (!scan_parse_int(scan_next_tok(&p), &bots)) return 0;
    nick = scan_next_tok(&p);
    if (!nick || !*nick) return 0;
    policy_tok = scan_next_tok(&p);
    if (policy_tok && *policy_tok) {
        if (ddz_res_policy_from_str(policy_tok, &res_policy) != 0) {
            res_policy = DDZ_RES_POLICY_NONE;
        }
    }

    if (ver != DDZ_PROTOCOL_VERSION) return 0;
    if (port != expected_port) return 0;
    if (phase < DDZ_PHASE_WAITING || phase > DDZ_PHASE_OVER) return 0;
    if (max_seats < 1 || max_seats > DDZ_NUM_SEATS) return 0;
    if (occupied < 0 || occupied > max_seats) return 0;
    if (bots < 0 || bots > max_seats) return 0;

    memset(out, 0, sizeof(*out));
    strncpy(out->ip, peer_ip, sizeof(out->ip) - 1);
    out->port = port;
    out->protocol_version = ver;
    out->phase = phase;
    out->occupied = occupied;
    out->max_seats = max_seats;
    out->bots = bots;
    if (strcmp(nick, "-") == 0) {
        out->host_nick[0] = '\0';
    } else {
        strncpy(out->host_nick, nick, DDZ_NICK_LEN - 1);
        out->host_nick[DDZ_NICK_LEN - 1] = '\0';
    }
    out->res_policy = res_policy;
    return 1;
}

static int is_local_ip_str(const char* ip_str, const uint32_t* local_ips, int n_local)
{
    int i;
    char tmp[64];

    if (strcmp(ip_str, "127.0.0.1") == 0) return 1;
    for (i = 0; i < n_local; ++i) {
        format_ipv4(local_ips[i], tmp, sizeof(tmp));
        if (strcmp(ip_str, tmp) == 0) return 1;
    }
    return 0;
}

static void add_or_update_room(DdzLanScanner* sc, const DdzLanRoom* room,
                               const uint32_t* local_ips, int n_local)
{
    DdzLanRoom r = *room;
    int i;
    int is_loopback;

    r.is_local = is_local_ip_str(r.ip, local_ips, n_local);
    is_loopback = (strcmp(r.ip, "127.0.0.1") == 0) ? 1 : 0;

    EnterCriticalSection(&sc->mu);
    if (is_loopback) {
        for (i = 0; i < sc->room_count; ++i) {
            if (sc->rooms[i].is_local &&
                strcmp(sc->rooms[i].ip, "127.0.0.1") != 0) {
                LeaveCriticalSection(&sc->mu);
                return;
            }
        }
    } else if (r.is_local) {
        for (i = 0; i < sc->room_count; ++i) {
            if (strcmp(sc->rooms[i].ip, "127.0.0.1") == 0) {
                sc->rooms[i] = r;
                LeaveCriticalSection(&sc->mu);
                return;
            }
        }
    }

    for (i = 0; i < sc->room_count; ++i) {
        if (strcmp(sc->rooms[i].ip, r.ip) == 0) {
            sc->rooms[i] = r;
            LeaveCriticalSection(&sc->mu);
            return;
        }
    }

    if (sc->room_count < DDZ_LAN_SCAN_MAX_ROOMS) {
        sc->rooms[sc->room_count++] = r;
    }
    LeaveCriticalSection(&sc->mu);
}

static int room_ip_known(DdzLanScanner* sc, uint32_t ip_host)
{
    char ip_str[64];
    int i;
    int is_loop = (ip_host == 0x7F000001u) ? 1 : 0;

    format_ipv4(ip_host, ip_str, sizeof(ip_str));

    EnterCriticalSection(&sc->mu);
    for (i = 0; i < sc->room_count; ++i) {
        if (strcmp(sc->rooms[i].ip, ip_str) == 0) {
            LeaveCriticalSection(&sc->mu);
            return 1;
        }
        if (is_loop && sc->rooms[i].is_local) {
            LeaveCriticalSection(&sc->mu);
            return 1;
        }
    }
    LeaveCriticalSection(&sc->mu);
    return 0;
}

static void add_target_unique(uint32_t* targets, int* n_targets, int cap, uint32_t ip)
{
    int i;
    if (*n_targets >= cap) return;
    for (i = 0; i < *n_targets; ++i) {
        if (targets[i] == ip) return;
    }
    targets[(*n_targets)++] = ip;
}

static void add_bcast_unique(char bcasts[SCAN_MAX_BCASTS][64], int* n_bcasts,
                             const char* ip_str)
{
    int i;
    if (*n_bcasts >= SCAN_MAX_BCASTS || !ip_str || !*ip_str) return;
    for (i = 0; i < *n_bcasts; ++i) {
        if (strcmp(bcasts[i], ip_str) == 0) return;
    }
    strncpy(bcasts[*n_bcasts], ip_str, 63);
    bcasts[*n_bcasts][63] = '\0';
    (*n_bcasts)++;
}

static void send_udp_probes(NetUdp* udp, int port,
                            char bcasts[SCAN_MAX_BCASTS][64], int n_bcasts)
{
    const char* msg = "PROBE\n";
    int len = 6;
    int i;
    if (!udp) return;
    for (i = 0; i < n_bcasts; ++i) {
        net_udp_send(udp, bcasts[i], port, msg, len);
    }
}

static void drain_udp(DdzLanScanner* sc, NetUdp* udp, int port,
                      const uint32_t* local_ips, int n_local)
{
    char buf[DDZ_LINE_MAX + 1];
    char peer_ip[64];
    int peer_port = 0;

    if (!udp) return;
    while (net_udp_recv(udp, buf, sizeof(buf), peer_ip, sizeof(peer_ip), &peer_port) > 0) {
        DdzLanRoom room;
        if (parse_room_line(buf, peer_ip, port, &room)) {
            add_or_update_room(sc, &room, local_ips, n_local);
        }
    }
}

static void close_slot(ScanSlot* sl)
{
    if (!sl) return;
    if (sl->conn) {
        net_close(sl->conn);
        sl->conn = NULL;
    }
    sl->state = SLOT_IDLE;
    sl->ip[0] = '\0';
}

static DWORD WINAPI scan_thread_proc(LPVOID arg)
{
    DdzLanScanner* sc = (DdzLanScanner*)arg;
    NetLocalIface ifaces[32];
    NetLocalIface lan_ifaces[32];
    uint32_t local_ips[SCAN_MAX_LOCAL_IPS];
    uint32_t prefixes[SCAN_MAX_PREFIXES];
    uint32_t* targets;
    char bcasts[SCAN_MAX_BCASTS][64];
    ScanSlot slots[SCAN_BATCH_SIZE];
    NetUdp* udp = NULL;
    int n_ifaces, n_lan = 0, n_local = 0, n_prefixes = 0;
    int n_targets = 0, n_bcasts = 0;
    int i, j, idx = 0;
    int udp_retry = 0;
    DWORD start_tick, deadline;

    if (!sc) return 0;

    if (net_init() != 0) {
        EnterCriticalSection(&sc->mu);
        sc->end_tick = GetTickCount();
        LeaveCriticalSection(&sc->mu);
        InterlockedExchange(&sc->running, 0);
        return 0;
    }

    targets = (uint32_t*)calloc(SCAN_MAX_TARGETS, sizeof(uint32_t));
    if (!targets) {
        EnterCriticalSection(&sc->mu);
        sc->end_tick = GetTickCount();
        LeaveCriticalSection(&sc->mu);
        InterlockedExchange(&sc->running, 0);
        net_shutdown();
        return 0;
    }

    n_ifaces = net_local_ifaces(ifaces, 32);
    for (i = 0; i < n_ifaces; ++i) {
        uint32_t ip = ifaces[i].ip;
        if (ifaces[i].is_loopback) continue;
        if ((ip >> 16) == 0xA9FEu) continue; /* skip 169.254.x.x */
        lan_ifaces[n_lan++] = ifaces[i];
    }

    /* Prioritize private LAN ranges: 192.168.* > 10.* > 172.16-31.* > others */
    for (i = 0; i < n_lan; ++i) {
        for (j = i + 1; j < n_lan; ++j) {
            if (private_ip_rank(lan_ifaces[j].ip) > private_ip_rank(lan_ifaces[i].ip)) {
                NetLocalIface tmp = lan_ifaces[i];
                lan_ifaces[i] = lan_ifaces[j];
                lan_ifaces[j] = tmp;
            }
        }
    }

    for (i = 0; i < n_lan && n_local < SCAN_MAX_LOCAL_IPS; ++i) {
        local_ips[n_local++] = lan_ifaces[i].ip;
        add_target_unique(targets, &n_targets, SCAN_MAX_TARGETS, lan_ifaces[i].ip);
    }
    add_target_unique(targets, &n_targets, SCAN_MAX_TARGETS, 0x7F000001u);

    for (i = 0; i < n_lan && n_prefixes < SCAN_MAX_PREFIXES; ++i) {
        uint32_t pref = lan_ifaces[i].ip & 0xFFFFFF00u;
        int dup = 0, k;
        for (k = 0; k < n_prefixes; ++k) {
            if (prefixes[k] == pref) { dup = 1; break; }
        }
        if (!dup) prefixes[n_prefixes++] = pref;
    }

    for (i = 0; i < n_prefixes; ++i) {
        int host;
        for (host = 1; host <= 254; ++host) {
            add_target_unique(targets, &n_targets, SCAN_MAX_TARGETS,
                              prefixes[i] | (uint32_t)host);
        }
    }

    add_bcast_unique(bcasts, &n_bcasts, "255.255.255.255");
    for (i = 0; i < n_lan; ++i) {
        char tmp[64];
        format_ipv4(lan_ifaces[i].bcast, tmp, sizeof(tmp));
        add_bcast_unique(bcasts, &n_bcasts, tmp);
        format_ipv4((lan_ifaces[i].ip & 0xFFFFFF00u) | 0xFFu, tmp, sizeof(tmp));
        add_bcast_unique(bcasts, &n_bcasts, tmp);
    }
    add_bcast_unique(bcasts, &n_bcasts, "127.0.0.1");

    start_tick = sc->start_tick;
    deadline = start_tick + (DWORD)sc->timeout_ms;

    udp = net_udp_open(0, 1);
    send_udp_probes(udp, sc->port, bcasts, n_bcasts);

    memset(slots, 0, sizeof(slots));

    while (idx < n_targets && !sc->cancel) {
        DWORD now = GetTickCount();
        DWORD batch_deadline;
        int rem;
        int batches_left;
        int budget;
        int count = 0;

        if ((int)(deadline - now) <= 0) break;
        rem = (int)(deadline - now);
        batches_left = (n_targets - idx + SCAN_BATCH_SIZE - 1) / SCAN_BATCH_SIZE;
        if (batches_left < 1) batches_left = 1;
        budget = rem / batches_left;
        if (budget < 400) budget = 400;
        if (budget > 2000) budget = 2000;
        if (budget > rem) budget = rem;

        batch_deadline = now + (DWORD)budget;

        while (idx < n_targets && count < SCAN_BATCH_SIZE && !sc->cancel) {
            uint32_t tip = targets[idx++];
            char ip_str[64];
            NetConn* c;

            if (room_ip_known(sc, tip)) continue;
            format_ipv4(tip, ip_str, sizeof(ip_str));
            c = net_connect_begin(ip_str, sc->port);
            if (!c) continue;

            slots[count].conn = c;
            slots[count].state = SLOT_CONNECTING;
            snprintf(slots[count].ip, sizeof(slots[count].ip), "%s", ip_str);
            ++count;
        }

        while (!sc->cancel) {
            fd_set rd, wr, ex;
            struct timeval tv;
            SOCKET uh;
            int active_tcp = 0;
            int has_fd = 0;
            int rc;
            DWORD elapsed;

            now = GetTickCount();
            elapsed = now - start_tick;
            if (udp_retry == 0 && elapsed >= 1000u) {
                send_udp_probes(udp, sc->port, bcasts, n_bcasts);
                udp_retry = 1;
            } else if (udp_retry == 1 && elapsed >= 3000u) {
                send_udp_probes(udp, sc->port, bcasts, n_bcasts);
                udp_retry = 2;
            }

            drain_udp(sc, udp, sc->port, local_ips, n_local);

            if ((int)(batch_deadline - now) <= 0) break;

            FD_ZERO(&rd);
            FD_ZERO(&wr);
            FD_ZERO(&ex);

            uh = (SOCKET)net_udp_handle(udp);
            if (uh != INVALID_SOCKET) {
                FD_SET(uh, &rd);
                has_fd = 1;
            }

            for (i = 0; i < count; ++i) {
                SOCKET sh;
                if (slots[i].state == SLOT_IDLE || !slots[i].conn) continue;
                sh = (SOCKET)net_handle(slots[i].conn);
                if (sh == INVALID_SOCKET) {
                    close_slot(&slots[i]);
                    continue;
                }
                ++active_tcp;
                has_fd = 1;
                if (slots[i].state == SLOT_CONNECTING) {
                    FD_SET(sh, &wr);
                    FD_SET(sh, &ex);
                } else if (slots[i].state == SLOT_PROBING) {
                    FD_SET(sh, &rd);
                    if (net_has_pending(slots[i].conn)) {
                        FD_SET(sh, &wr);
                    }
                }
            }

            if (active_tcp == 0) break;
            if (!has_fd) {
                Sleep(30);
                continue;
            }

            tv.tv_sec = 0;
            tv.tv_usec = 30000;
            rc = select(0, &rd, &wr, &ex, &tv);
            if (rc <= 0) continue;

            if (uh != INVALID_SOCKET && FD_ISSET(uh, &rd)) {
                drain_udp(sc, udp, sc->port, local_ips, n_local);
            }

            for (i = 0; i < count; ++i) {
                SOCKET sh;
                if (slots[i].state == SLOT_IDLE || !slots[i].conn) continue;
                sh = (SOCKET)net_handle(slots[i].conn);
                if (sh == INVALID_SOCKET) {
                    close_slot(&slots[i]);
                    continue;
                }

                if (slots[i].state == SLOT_CONNECTING) {
                    if (FD_ISSET(sh, &ex)) {
                        close_slot(&slots[i]);
                        continue;
                    }
                    if (FD_ISSET(sh, &wr)) {
                        if (net_connect_check(slots[i].conn) == 1) {
                            if (net_send_line(slots[i].conn, "PROBE") == 0) {
                                slots[i].state = SLOT_PROBING;
                            } else {
                                close_slot(&slots[i]);
                            }
                        } else {
                            close_slot(&slots[i]);
                        }
                    }
                } else if (slots[i].state == SLOT_PROBING) {
                    if (FD_ISSET(sh, &wr)) {
                        if (net_send_pending(slots[i].conn) < 0) {
                            close_slot(&slots[i]);
                            continue;
                        }
                    }
                    if (FD_ISSET(sh, &rd)) {
                        for (;;) {
                            char line[DDZ_LINE_MAX + 1];
                            int r = net_recv_line(slots[i].conn, line, sizeof(line));
                            if (r > 0) {
                                DdzLanRoom room;
                                if (parse_room_line(line, slots[i].ip, sc->port, &room)) {
                                    add_or_update_room(sc, &room, local_ips, n_local);
                                }
                                close_slot(&slots[i]);
                                break;
                            }
                            if (r == 0) break;
                            close_slot(&slots[i]);
                            break;
                        }
                    }
                }
            }
        }

        for (i = 0; i < count; ++i) {
            close_slot(&slots[i]);
        }
    }

    /* Ensure brief UDP discovery window even if local interface list was minimal */
    while (!sc->cancel && udp) {
        DWORD now = GetTickCount();
        DWORD elapsed = now - start_tick;
        fd_set rd;
        struct timeval tv;
        SOCKET uh;

        drain_udp(sc, udp, sc->port, local_ips, n_local);
        if (elapsed >= 500u || (int)(deadline - now) <= 0) break;

        uh = (SOCKET)net_udp_handle(udp);
        if (uh == INVALID_SOCKET) break;
        FD_ZERO(&rd);
        FD_SET(uh, &rd);
        tv.tv_sec = 0;
        tv.tv_usec = 30000;
        if (select(0, &rd, NULL, NULL, &tv) > 0) {
            drain_udp(sc, udp, sc->port, local_ips, n_local);
        }
    }

    net_udp_close(udp);
    free(targets);

    EnterCriticalSection(&sc->mu);
    sc->end_tick = GetTickCount();
    LeaveCriticalSection(&sc->mu);
    InterlockedExchange(&sc->running, 0);

    net_shutdown();
    return 0;
}

DdzLanScanner* ddz_lan_scanner_new(void)
{
    DdzLanScanner* sc = (DdzLanScanner*)calloc(1, sizeof(DdzLanScanner));
    if (!sc) return NULL;
    InitializeCriticalSection(&sc->mu);
    return sc;
}

void ddz_lan_scanner_free(DdzLanScanner* sc)
{
    if (!sc) return;
    ddz_lan_scanner_stop(sc);
    DeleteCriticalSection(&sc->mu);
    free(sc);
}

int ddz_lan_scanner_start(DdzLanScanner* sc, int port, int timeout_ms)
{
    if (!sc) return -1;
    ddz_lan_scanner_stop(sc);

    if (port <= 0 || port > 65535) port = DDZ_DEFAULT_PORT;
    if (timeout_ms <= 0) timeout_ms = DDZ_LAN_SCAN_TIMEOUT_MS;

    EnterCriticalSection(&sc->mu);
    memset(sc->rooms, 0, sizeof(sc->rooms));
    sc->room_count = 0;
    sc->port = port;
    sc->timeout_ms = timeout_ms;
    sc->start_tick = GetTickCount();
    sc->end_tick = 0;
    LeaveCriticalSection(&sc->mu);

    InterlockedExchange(&sc->cancel, 0);
    InterlockedExchange(&sc->running, 1);

    sc->th = CreateThread(NULL, 0, scan_thread_proc, sc, 0, NULL);
    if (!sc->th) {
        InterlockedExchange(&sc->running, 0);
        return -1;
    }
    return 0;
}

void ddz_lan_scanner_stop(DdzLanScanner* sc)
{
    if (!sc) return;
    InterlockedExchange(&sc->cancel, 1);
    if (sc->th) {
        WaitForSingleObject(sc->th, INFINITE);
        CloseHandle(sc->th);
        sc->th = NULL;
    }
    InterlockedExchange(&sc->running, 0);
}

int ddz_lan_scanner_running(DdzLanScanner* sc)
{
    if (!sc) return 0;
    return InterlockedCompareExchange(&sc->running, 0, 0) ? 1 : 0;
}

int ddz_lan_scanner_elapsed_ms(DdzLanScanner* sc)
{
    DWORD start_t, end_t;
    int is_run;
    int ms;

    if (!sc) return 0;
    is_run = ddz_lan_scanner_running(sc);
    EnterCriticalSection(&sc->mu);
    start_t = sc->start_tick;
    end_t = sc->end_tick;
    LeaveCriticalSection(&sc->mu);

    if (start_t == 0) return 0;
    ms = (int)((is_run ? GetTickCount() : end_t) - start_t);
    return (ms < 0) ? 0 : ms;
}

int ddz_lan_scanner_results(DdzLanScanner* sc, DdzLanRoom* out, int cap)
{
    int n, i;
    if (!sc) return 0;
    EnterCriticalSection(&sc->mu);
    n = sc->room_count;
    if (out && cap > 0) {
        int copy_n = (n < cap) ? n : cap;
        for (i = 0; i < copy_n; ++i) {
            out[i] = sc->rooms[i];
        }
    }
    LeaveCriticalSection(&sc->mu);
    return n;
}
