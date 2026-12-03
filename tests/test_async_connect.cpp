/* ============================================================================
 *  test_async_connect.cpp -- non-blocking ddz_client_connect_async tests
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "ddz_server.h"
#include "ddz_client.h"
#include "tcp.h"

#include <stdio.h>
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

static int find_unused_local_port(void)
{
    SOCKET s;
    struct sockaddr_in addr;
    int len = (int)sizeof(addr);
    int port = 0;

    s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return 19599;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    addr.sin_port = 0;
    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) == 0 &&
        getsockname(s, (struct sockaddr*)&addr, &len) == 0) {
        port = (int)ntohs(addr.sin_port);
    }
    closesocket(s);
    return (port > 0) ? port : 19599;
}

static int wait_for_outcome(DdzClient* cli, int timeout_ms,
                            int* out_connected, int* out_disconnected)
{
    DWORD start = GetTickCount();
    *out_connected = 0;
    *out_disconnected = 0;

    while ((int)(GetTickCount() - start) < timeout_ms) {
        DdzEvent ev[16];
        int n = ddz_client_poll(cli, ev, 16);
        int i;
        if (n < 0) {
            *out_disconnected = 1;
            return 1;
        }
        for (i = 0; i < n; ++i) {
            if (ev[i].type == DDZ_EV_CONNECTED) {
                *out_connected = 1;
                return 1;
            }
            if (ev[i].type == DDZ_EV_DISCONNECTED) {
                *out_disconnected = 1;
                return 1;
            }
        }
        Sleep(10);
    }
    return 0;
}

int main(void)
{
    DdzServerConfig cfg;
    DdzServer* srv = NULL;
    DdzClient* cli = NULL;
    int srv_port = 19531;
    int closed_port;
    DWORD t0, dt;
    int got_conn = 0, got_disc = 0;

    if (net_init() != 0) {
        printf("net_init failed\n");
        return 1;
    }

    /* 1. Invalid args rejected synchronously */
    printf("[async_connect] invalid arguments\n");
    cli = ddz_client_new();
    check(cli != NULL, "ddz_client_new succeeds");
    if (cli) {
        check(ddz_client_connect_async(cli, NULL, 9527, "Alice", 1000) < 0,
              "NULL host rejected");
        check(ddz_client_connect_async(cli, "", 9527, "Alice", 1000) < 0,
              "empty host rejected");
        check(ddz_client_connect_async(cli, "127.0.0.1", 0, "Alice", 1000) < 0,
              "port 0 rejected");
        check(ddz_client_connect_async(cli, "127.0.0.1", 70000, "Alice", 1000) < 0,
              "port > 65535 rejected");
        ddz_client_free(cli);
        cli = NULL;
    }

    /* 2. Async connect to online local server */
    printf("[async_connect] online local server\n");
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = srv_port;
    cfg.bot_seats = 4;
    cfg.first_bidder = 0;
    cfg.seed = 123;
    cfg.verbose = 0;
    srv = ddz_server_new(&cfg);
    check(srv != NULL, "ddz_server_new succeeds");
    if (srv) {
        check(ddz_server_start_async(srv) == 0, "ddz_server_start_async succeeds");
        Sleep(30);

        cli = ddz_client_new();
        check(cli != NULL, "client created for online test");
        if (cli) {
            t0 = GetTickCount();
            check(ddz_client_connect_async(cli, "127.0.0.1", srv_port, "Alice", 3000) == 0,
                  "connect_async returns 0 on online server");
            dt = GetTickCount() - t0;
            check(dt < 150u, "connect_async call is non-blocking (< 150ms)");
            check(wait_for_outcome(cli, 3000, &got_conn, &got_disc) == 1 && got_conn == 1,
                  "receives DDZ_EV_CONNECTED");
            check(ddz_client_connected(cli) == 1, "ddz_client_connected == 1");
            check(ddz_client_connecting(cli) == 0, "ddz_client_connecting == 0 after connect");
            ddz_client_free(cli);
            cli = NULL;
        }
        ddz_server_stop(srv);
        ddz_server_free(srv);
        srv = NULL;
    }

    /* 3. Async connect to closed local port (connection refused) */
    printf("[async_connect] closed local port\n");
    closed_port = find_unused_local_port();
    cli = ddz_client_new();
    check(cli != NULL, "client created for refused test");
    if (cli) {
        t0 = GetTickCount();
        check(ddz_client_connect_async(cli, "127.0.0.1", closed_port, "Alice", 3000) == 0,
              "connect_async returns 0 on closed port");
        dt = GetTickCount() - t0;
        check(dt < 150u, "connect_async on closed port is non-blocking (< 150ms)");
        check(wait_for_outcome(cli, 3500, &got_conn, &got_disc) == 1 && got_disc == 1,
              "closed port emits DDZ_EV_DISCONNECTED");
        check(ddz_client_connecting(cli) == 0, "ddz_client_connecting == 0 after failure");
        check(ddz_client_last_error(cli)[0] != '\0', "last_error populated on refused port");
        ddz_client_free(cli);
        cli = NULL;
    }

    /* 4. Async connect to offline/blackhole IP respects short timeout */
    printf("[async_connect] offline/blackhole IP timeout\n");
    cli = ddz_client_new();
    check(cli != NULL, "client created for timeout test");
    if (cli) {
        t0 = GetTickCount();
        check(ddz_client_connect_async(cli, "192.0.2.1", 9527, "Alice", 600) == 0,
              "connect_async returns 0 on blackhole IP");
        dt = GetTickCount() - t0;
        check(dt < 150u, "connect_async on blackhole IP is non-blocking (< 150ms)");
        check(wait_for_outcome(cli, 1200, &got_conn, &got_disc) == 1 && got_disc == 1,
              "blackhole IP fails with DDZ_EV_DISCONNECTED within timeout + 600ms");
        dt = GetTickCount() - t0;
        check(dt < 1200u, "blackhole IP did not hang (elapsed < 1200ms)");
        check(ddz_client_connecting(cli) == 0, "ddz_client_connecting == 0 after timeout");
        check(ddz_client_last_error(cli)[0] != '\0', "last_error populated on timeout");
        ddz_client_free(cli);
        cli = NULL;
    }

    /* 5. Cancel in-flight async connect promptly */
    printf("[async_connect] cancel in-flight connect\n");
    cli = ddz_client_new();
    check(cli != NULL, "client created for cancel test");
    if (cli) {
        t0 = GetTickCount();
        check(ddz_client_connect_async(cli, "192.0.2.1", 9527, "Alice", 5000) == 0,
              "connect_async starts 5000ms connect for cancel test");
        dt = GetTickCount() - t0;
        check(dt < 150u, "cancel test connect_async is non-blocking (< 150ms)");
        Sleep(30);
        t0 = GetTickCount();
        ddz_client_close(cli);
        dt = GetTickCount() - t0;
        check(dt < 400u, "ddz_client_close cancels promptly (< 400ms)");
        check(ddz_client_connecting(cli) == 0, "ddz_client_connecting == 0 after close");
        ddz_client_free(cli);
        cli = NULL;
    }

    /* 6. Deterministic silent server (accepts TCP / backlog, never sends HELLO) */
    printf("[async_connect] silent server HELLO timeout & cancel\n");
    {
        NetListener* silent = net_listen(19532);
        check(silent != NULL, "net_listen(19532) succeeds");
        if (silent) {
            cli = ddz_client_new();
            check(cli != NULL, "client created for silent server timeout");
            if (cli) {
                t0 = GetTickCount();
                check(ddz_client_connect_async(cli, "127.0.0.1", 19532, "SilentTest", 500) == 0,
                      "connect_async returns 0 on silent server");
                dt = GetTickCount() - t0;
                check(dt < 150u, "silent server connect_async is non-blocking (< 150ms)");
                check(wait_for_outcome(cli, 1200, &got_conn, &got_disc) == 1 && got_disc == 1,
                      "silent server times out with DDZ_EV_DISCONNECTED");
                dt = GetTickCount() - t0;
                check(dt < 1200u, "silent server timeout elapsed < 1200ms");
                check(ddz_client_connecting(cli) == 0, "ddz_client_connecting == 0 after silent timeout");
                check(strstr(ddz_client_last_error(cli), "timeout") != NULL,
                      "silent server last_error mentions timeout");
                ddz_client_free(cli);
                cli = NULL;
            }

            cli = ddz_client_new();
            check(cli != NULL, "client created for silent server cancel");
            if (cli) {
                t0 = GetTickCount();
                check(ddz_client_connect_async(cli, "127.0.0.1", 19532, "SilentCancel", 5000) == 0,
                      "connect_async starts 5000ms silent connect for cancel");
                dt = GetTickCount() - t0;
                check(dt < 150u, "silent cancel connect_async is non-blocking (< 150ms)");
                Sleep(30);
                t0 = GetTickCount();
                ddz_client_close(cli);
                dt = GetTickCount() - t0;
                check(dt < 400u, "ddz_client_close cancels silent connect promptly (< 400ms)");
                check(ddz_client_connecting(cli) == 0, "ddz_client_connecting == 0 after silent cancel");
                ddz_client_free(cli);
                cli = NULL;
            }

            net_listener_free(silent);
        }
    }

    net_shutdown();
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
