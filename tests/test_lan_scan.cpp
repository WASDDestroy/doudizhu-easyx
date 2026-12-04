/* ============================================================================
 *  test_lan_scan.cpp -- PROBE/ROOM protocol v2 & LAN scanner tests
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "ddz_server.h"
#include "ddz_client.h"
#include "tcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

static void check(int cond, const char* what)
{
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        printf("  FAIL: %s\n", what);
    }
}

static int wait_client_connected(DdzClient* cli, int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        DdzEvent ev[16];
        int n = ddz_client_poll(cli, ev, 16);
        int i;
        if (n < 0) return 0;
        for (i = 0; i < n; ++i) {
            if (ev[i].type == DDZ_EV_CONNECTED) return 1;
        }
        Sleep(10);
    }
    return 0;
}

static int tcp_probe_once(const char* ip, int port, char* out, int cap, int timeout_ms)
{
    NetConn* c = net_connect(ip, port);
    DWORD start = GetTickCount();
    if (!c) return -1;
    if (net_send_line(c, "PROBE") != 0) {
        net_close(c);
        return -1;
    }
    while ((int)(GetTickCount() - start) < timeout_ms) {
        int r;
        net_send_pending(c);
        r = net_recv_line(c, out, cap);
        if (r > 0) {
            net_close(c);
            return r;
        }
        if (r < 0) {
            net_close(c);
            return -1;
        }
        Sleep(10);
    }
    net_close(c);
    return 0;
}

static int udp_probe_once(const char* ip, int port, char* out, int cap, int timeout_ms)
{
    NetUdp* u = net_udp_open(0, 0);
    DWORD start = GetTickCount();
    char peer[64];
    int pport = 0;
    int got = 0;

    if (!u) return -1;
    if (net_udp_send(u, ip, port, "PROBE\n", 6) != 0) {
        net_udp_close(u);
        return -1;
    }
    while ((int)(GetTickCount() - start) < timeout_ms) {
        int r = net_udp_recv(u, out, cap, peer, (int)sizeof(peer), &pport);
        if (r > 0) {
            int len = (int)strlen(out);
            while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) {
                out[--len] = '\0';
            }
            got = 1;
            break;
        }
        Sleep(10);
    }
    net_udp_close(u);
    return got;
}

static void test_policy_probe_and_scan(int port, int policy, const char* policy_str)
{
    DdzServerConfig cfg;
    DdzServer* srv = NULL;
    DdzLanScanner* sc = NULL;
    DdzLanRoom rooms[DDZ_LAN_SCAN_MAX_ROOMS];
    char line[DDZ_LINE_MAX + 1];
    char expect[128];
    int n, got, found = 0;

    printf("[lan_scan] policy %s on port %d\n", policy_str, port);
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = port;
    cfg.bot_seats = 4; /* 1 bot on seat 2 */
    cfg.first_bidder = 0;
    cfg.seed = 24680u;
    cfg.res_policy = policy;

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "policy test server created");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "policy test server started");
    Sleep(30);

    snprintf(expect, sizeof(expect), "ROOM %d %d 0 1 3 1 - %s",
             DDZ_PROTOCOL_VERSION, port, policy_str);

    line[0] = '\0';
    n = tcp_probe_once("127.0.0.1", port, line, (int)sizeof(line), 2000);
    check(n > 0 && strcmp(line, expect) == 0,
          "TCP PROBE reply includes protocol v2 and expected policy token");

    line[0] = '\0';
    got = udp_probe_once("127.0.0.1", port, line, (int)sizeof(line), 2000);
    check(got == 1 && strcmp(line, expect) == 0,
          "UDP PROBE reply includes protocol v2 and expected policy token");

    sc = ddz_lan_scanner_new();
    check(sc != NULL, "policy scanner created");
    if (sc) {
        DWORD start = GetTickCount();
        check(ddz_lan_scanner_start(sc, port, 3000) == 0, "policy scanner started");
        while ((int)(GetTickCount() - start) < 3000) {
            found = ddz_lan_scanner_results(sc, rooms, DDZ_LAN_SCAN_MAX_ROOMS);
            if (found > 0) break;
            Sleep(25);
        }
        check(found >= 1, "policy scanner discovers room");
        if (found >= 1) {
            check(rooms[0].port == port, "discovered policy room port matches");
            check(rooms[0].protocol_version == DDZ_PROTOCOL_VERSION,
                  "discovered policy room protocol_version == 2");
            check(rooms[0].res_policy == policy,
                  "discovered policy room res_policy matches server policy");
        }
        ddz_lan_scanner_stop(sc);
        ddz_lan_scanner_free(sc);
    }

    ddz_server_stop(srv);
    ddz_server_free(srv);
}

int main(void)
{
    DdzServerConfig cfg;
    DdzServer* srv = NULL;
    DdzServer* srv2 = NULL;
    DdzClient* alice = NULL;
    DdzClient* extra = NULL;
    DdzLanScanner* sc = NULL;
    DdzLanRoom rooms[DDZ_LAN_SCAN_MAX_ROOMS];
    char line[DDZ_LINE_MAX + 1];
    int n;

    if (net_init() != 0) {
        printf("net_init failed\n");
        return 1;
    }

    /* 1. Start server on 9527 with 1 bot and connect Alice */
    printf("[lan_scan] server 9527 + Alice (policy NONE)\n");
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = DDZ_DEFAULT_PORT;
    cfg.bot_seats = 4; /* seat 2 is bot */
    cfg.first_bidder = 0;
    cfg.seed = 12345;
    cfg.verbose = 0;
    cfg.res_policy = DDZ_RES_POLICY_NONE;

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "ddz_server_new(9527) succeeds");
    if (!srv) {
        net_shutdown();
        return 1;
    }
    check(ddz_server_start_async(srv) == 0, "ddz_server_start_async(9527) succeeds");
    Sleep(30);

    alice = ddz_client_new();
    check(alice != NULL, "alice client created");
    check(ddz_client_connect(alice, "127.0.0.1", DDZ_DEFAULT_PORT, "Alice") == 0,
          "alice TCP connect succeeds");
    check(wait_client_connected(alice, 3000) == 1, "alice receives EV_CONNECTED");

    /* 2. TCP PROBE without JOIN */
    printf("[lan_scan] TCP PROBE\n");
    line[0] = '\0';
    n = tcp_probe_once("127.0.0.1", DDZ_DEFAULT_PORT, line, sizeof(line), 2000);
    check(n > 0, "TCP PROBE receives reply");
    check(strcmp(line, "ROOM 2 9527 0 2 3 1 Alice NONE") == 0,
          "TCP PROBE reply matches ROOM 2 9527 0 2 3 1 Alice NONE");

    Sleep(50);
    {
        DdzEvent ev[16];
        int pn = ddz_client_poll(alice, ev, 16);
        int i, saw_disc = 0;
        for (i = 0; i < pn; ++i) {
            if (ev[i].type == DDZ_EV_DISCONNECTED) saw_disc = 1;
        }
        check(pn >= 0 && !saw_disc && ddz_client_connected(alice) == 1,
              "disconnecting unjoined PROBE does not disrupt Alice");
    }

    /* 3. UDP PROBE */
    printf("[lan_scan] UDP PROBE\n");
    {
        char ubuf[DDZ_LINE_MAX + 1];
        int got = udp_probe_once("127.0.0.1", DDZ_DEFAULT_PORT, ubuf, (int)sizeof(ubuf), 2000);
        check(got == 1, "UDP PROBE receives reply");
        if (got == 1) {
            check(strcmp(ubuf, "ROOM 2 9527 0 2 3 1 Alice NONE") == 0,
                  "UDP PROBE reply matches ROOM 2 9527 0 2 3 1 Alice NONE");
        }
    }

    /* 4. DdzLanScanner discovers 9527 room */
    printf("[lan_scan] DdzLanScanner discovery\n");
    sc = ddz_lan_scanner_new();
    check(sc != NULL, "ddz_lan_scanner_new succeeds");
    if (sc) {
        DWORD start = GetTickCount();
        int found = 0;
        check(ddz_lan_scanner_start(sc, DDZ_DEFAULT_PORT, 3000) == 0,
              "ddz_lan_scanner_start(9527) succeeds");
        while ((int)(GetTickCount() - start) < 3000) {
            found = ddz_lan_scanner_results(sc, rooms, DDZ_LAN_SCAN_MAX_ROOMS);
            if (found > 0) break;
            Sleep(25);
        }
        check(found >= 1, "scanner finds at least 1 room on port 9527");
        if (found >= 1) {
            check(rooms[0].port == DDZ_DEFAULT_PORT, "discovered room port == 9527");
            check(rooms[0].protocol_version == DDZ_PROTOCOL_VERSION,
                  "discovered protocol_version == 2");
            check(rooms[0].phase == DDZ_PHASE_WAITING, "discovered phase == WAITING");
            check(rooms[0].occupied == 2, "discovered occupied == 2");
            check(rooms[0].max_seats == 3, "discovered max_seats == 3");
            check(rooms[0].bots == 1, "discovered bots == 1");
            check(strcmp(rooms[0].host_nick, "Alice") == 0, "discovered host_nick == Alice");
            check(rooms[0].is_local == 1, "discovered room marked is_local == 1");
            check(rooms[0].res_policy == DDZ_RES_POLICY_NONE,
                  "discovered res_policy == DDZ_RES_POLICY_NONE");
        }
        ddz_lan_scanner_stop(sc);
        check(ddz_lan_scanner_running(sc) == 0, "ddz_lan_scanner_stop clears running");
    }

    /* 5. Full room still answers PROBE, while JOIN gets ROOM_FULL */
    printf("[lan_scan] full room PROBE vs JOIN\n");
    check(ddz_server_fill_bots(srv) == 0, "fill_bots succeeds");
    Sleep(150);
    {
        DdzEvent ev[16];
        ddz_client_poll(alice, ev, 16);
    }
    line[0] = '\0';
    n = tcp_probe_once("127.0.0.1", DDZ_DEFAULT_PORT, line, sizeof(line), 2000);
    check(n > 0, "TCP PROBE on full room succeeds");
    check(strcmp(line, "ROOM 2 9527 0 3 3 2 Alice NONE") == 0,
          "full room PROBE reports 3/3 occupied, 2 bots, NONE");

    extra = ddz_client_new();
    check(extra != NULL, "extra client created");
    if (extra) {
        if (ddz_client_connect(extra, "127.0.0.1", DDZ_DEFAULT_PORT, "Extra") == 0) {
            DWORD start = GetTickCount();
            int got_full_or_disc = 0;
            while ((int)(GetTickCount() - start) < 2000) {
                DdzEvent ev[8];
                int en = ddz_client_poll(extra, ev, 8);
                int i;
                if (en < 0) { got_full_or_disc = 1; break; }
                for (i = 0; i < en; ++i) {
                    if ((ev[i].type == DDZ_EV_ERROR && ev[i].value == DDZ_ERR_ROOM_FULL) ||
                        ev[i].type == DDZ_EV_DISCONNECTED) {
                        got_full_or_disc = 1;
                    }
                }
                if (got_full_or_disc) break;
                Sleep(10);
            }
            check(got_full_or_disc == 1, "extra JOIN rejected with ROOM_FULL / disconnect");
        }
        ddz_client_free(extra);
        extra = NULL;
    }

    ddz_client_free(alice);
    alice = NULL;
    ddz_server_stop(srv);
    ddz_server_free(srv);
    srv = NULL;

    /* 6. Port isolation: server on 19527 must NOT be found when scanning 9527 */
    printf("[lan_scan] port 9527 isolation check\n");
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = 19527;
    cfg.bot_seats = 6;
    cfg.first_bidder = 0;
    cfg.seed = 54321;
    srv2 = ddz_server_new(&cfg);
    check(srv2 != NULL, "ddz_server_new(19527) succeeds");
    if (srv2 && sc) {
        DWORD start = GetTickCount();
        int found;
        check(ddz_server_start_async(srv2) == 0, "ddz_server_start_async(19527) succeeds");
        Sleep(30);
        check(ddz_lan_scanner_start(sc, DDZ_DEFAULT_PORT, 1200) == 0,
              "scanner start on 9527 with 19527 server up");
        while (ddz_lan_scanner_running(sc) && (int)(GetTickCount() - start) < 5000) {
            Sleep(25);
        }
        check(ddz_lan_scanner_running(sc) == 0, "scanner finished within timeout");
        found = ddz_lan_scanner_results(sc, rooms, DDZ_LAN_SCAN_MAX_ROOMS);
        check(found == 0, "scanner on 9527 ignores server on port 19527");
    }

    if (sc) ddz_lan_scanner_free(sc);
    if (srv2) {
        ddz_server_stop(srv2);
        ddz_server_free(srv2);
    }

    /* 7. Protocol v2 policy propagation: OPTIONAL and REQUIRED */
    test_policy_probe_and_scan(19528, DDZ_RES_POLICY_OPTIONAL, "OPTIONAL");
    test_policy_probe_and_scan(19529, DDZ_RES_POLICY_REQUIRED, "REQUIRED");

    net_shutdown();

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
