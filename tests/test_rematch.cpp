/* ============================================================================
 *  test_rematch.cpp -- End-to-end TCP rematch & post-game READY tests
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "ddz_server.h"
#include "ddz_client.h"
#include "ddz_bot.h"
#include "ddz_rules.h"
#include "tcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_REMATCH_PORT 19541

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

typedef struct {
    DdzClient* cli;
    int        connected;
    int        got_start;
    int        got_hand_17;
    int        got_bid_turn;
    int        got_over;
    int        err_count;
    int        last_err;
    int        bids_seen;
    int        rematch_req_count;
    int        rematch_req_seats[8];
    char       rematch_req_nicks[8][DDZ_NICK_LEN];
} ClientState;

static void reset_round_flags(ClientState* cs, int n)
{
    int i;
    for (i = 0; i < n; ++i) {
        cs[i].got_start = 0;
        cs[i].got_hand_17 = 0;
        cs[i].got_bid_turn = 0;
        cs[i].got_over = 0;
        cs[i].err_count = 0;
        cs[i].last_err = 0;
        cs[i].bids_seen = 0;
        cs[i].rematch_req_count = 0;
        memset(cs[i].rematch_req_seats, 0, sizeof(cs[i].rematch_req_seats));
        memset(cs[i].rematch_req_nicks, 0, sizeof(cs[i].rematch_req_nicks));
    }
}

static void process_events(ClientState* cs, int idx, int auto_play)
{
    DdzEvent ev[32];
    int n = ddz_client_poll(cs[idx].cli, ev, 32);
    int i;

    if (n < 0) return;

    for (i = 0; i < n; ++i) {
        DdzEvent* e = &ev[i];
        switch (e->type) {
        case DDZ_EV_CONNECTED:
            cs[idx].connected = 1;
            break;
        case DDZ_EV_START:
            cs[idx].got_start = 1;
            cs[idx].bids_seen = 0;
            break;
        case DDZ_EV_REDEAL:
            cs[idx].bids_seen = 0;
            break;
        case DDZ_EV_HAND:
            if (e->ncards == 17) cs[idx].got_hand_17 = 1;
            break;
        case DDZ_EV_BID_DONE:
            ++cs[idx].bids_seen;
            break;
        case DDZ_EV_BID_TURN:
            cs[idx].got_bid_turn = 1;
            if (auto_play && e->seat == ddz_client_my_seat(cs[idx].cli)) {
                DdzBotView v;
                int score;
                memset(&v, 0, sizeof(v));
                v.seat = e->seat;
                v.hand_n = ddz_client_hand(cs[idx].cli, v.hand, DDZ_MAX_HAND);
                v.landlord = ddz_client_landlord(cs[idx].cli);
                score = ddz_bot_bid(&v, e->value, (cs[idx].bids_seen >= DDZ_NUM_SEATS - 1) ? 1 : 0);
                ddz_client_bid(cs[idx].cli, score);
            }
            break;
        case DDZ_EV_TURN:
            if (auto_play && e->seat == ddz_client_my_seat(cs[idx].cli)) {
                DdzBotView v;
                int cards[DDZ_MAX_HAND];
                int cnt;
                memset(&v, 0, sizeof(v));
                v.seat = e->seat;
                v.hand_n = ddz_client_hand(cs[idx].cli, v.hand, DDZ_MAX_HAND);
                v.landlord = ddz_client_landlord(cs[idx].cli);
                v.lead = e->lead;
                if (!e->lead) {
                    v.last.type = e->last_type;
                    v.last.main = e->last_main;
                    v.last.len  = e->last_len;
                }
                cnt = ddz_bot_decide(&v, cards, DDZ_MAX_HAND);
                if (cnt > 0) {
                    ddz_client_play(cs[idx].cli, cards, cnt);
                } else {
                    ddz_client_pass(cs[idx].cli);
                }
            }
            break;
        case DDZ_EV_OVER:
            cs[idx].got_over = 1;
            break;
        case DDZ_EV_ERROR:
            ++cs[idx].err_count;
            cs[idx].last_err = e->value;
            break;
        case DDZ_EV_REMATCH_REQ:
            if (cs[idx].rematch_req_count < 8) {
                int slot = cs[idx].rematch_req_count;
                cs[idx].rematch_req_seats[slot] = e->seat;
                snprintf(cs[idx].rematch_req_nicks[slot], DDZ_NICK_LEN, "%s", e->text);
            }
            ++cs[idx].rematch_req_count;
            break;
        default:
            break;
        }
    }
}

static void pump_all(ClientState* cs, int n, int duration_ms, int auto_play)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < duration_ms) {
        int i;
        for (i = 0; i < n; ++i) {
            process_events(cs, i, auto_play);
        }
        Sleep(5);
    }
}

static int wait_all_connected(ClientState* cs, int n, int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        int i, all = 1;
        for (i = 0; i < n; ++i) {
            process_events(cs, i, 0);
            if (!cs[i].connected) all = 0;
        }
        if (all) return 1;
        Sleep(5);
    }
    return 0;
}

static int wait_all_over(ClientState* cs, int n, int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        int i, all = 1;
        for (i = 0; i < n; ++i) {
            process_events(cs, i, 1);
            if (!cs[i].got_over) all = 0;
        }
        if (all) return 1;
        Sleep(5);
    }
    return 0;
}

static int wait_all_started(ClientState* cs, int n, int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        int i, all_start = 1, all_hand = 1, any_bid = 0;
        for (i = 0; i < n; ++i) {
            process_events(cs, i, 0);
            if (!cs[i].got_start) all_start = 0;
            if (!cs[i].got_hand_17) all_hand = 0;
            if (cs[i].got_bid_turn) any_bid = 1;
        }
        if (all_start && all_hand && any_bid) return 1;
        Sleep(5);
    }
    return 0;
}

static int tcp_probe_phase(const char* ip, int port, int* out_phase, int timeout_ms)
{
    NetConn* c = net_connect(ip, port);
    DWORD start = GetTickCount();
    char buf[DDZ_LINE_MAX + 1];

    if (!c) return 0;
    if (net_send_line(c, "PROBE") != 0) {
        net_close(c);
        return 0;
    }

    while ((int)(GetTickCount() - start) < timeout_ms) {
        int r;
        net_send_pending(c);
        r = net_recv_line(c, buf, sizeof(buf));
        if (r > 0) {
            int ver = 0, rport = 0, phase = -1;
            net_close(c);
            if (sscanf(buf, "ROOM %d %d %d", &ver, &rport, &phase) == 3) {
                *out_phase = phase;
                return 1;
            }
            return 0;
        }
        if (r < 0) {
            net_close(c);
            return 0;
        }
        Sleep(5);
    }
    net_close(c);
    return 0;
}

int main(void)
{
    DdzServerConfig cfg;
    DdzServer* srv = NULL;
    ClientState cs[DDZ_NUM_SEATS];
    const char* nicks[DDZ_NUM_SEATS] = {"Alice", "Bob", "Carol"};
    int i;
    int probe_phase = -1;

    if (net_init() != 0) {
        printf("net_init failed\n");
        return 1;
    }

    memset(cs, 0, sizeof(cs));
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_REMATCH_PORT;
    cfg.bot_seats = 0;
    cfg.first_bidder = 0;
    cfg.seed = 20240101u;
    cfg.verbose = 0;

    printf("[rematch] start server and connect 3 clients\n");
    srv = ddz_server_new(&cfg);
    check(srv != NULL, "ddz_server_new succeeds");
    if (!srv) {
        net_shutdown();
        return 1;
    }
    check(ddz_server_start_async(srv) == 0, "ddz_server_start_async succeeds");
    Sleep(30);

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        cs[i].cli = ddz_client_new();
        check(cs[i].cli != NULL, "client created");
        if (cs[i].cli) {
            check(ddz_client_connect(cs[i].cli, "127.0.0.1", TEST_REMATCH_PORT, nicks[i]) == 0,
                  "client connects");
            check(wait_all_connected(cs, i + 1, 3000) == 1, "client connected in seat order");
        }
    }
    check(wait_all_connected(cs, DDZ_NUM_SEATS, 3000) == 1, "all 3 clients connected");

    /* Round 1 */
    printf("[rematch] play round 1 to completion\n");
    reset_round_flags(cs, DDZ_NUM_SEATS);
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        check(ddz_client_ready(cs[i].cli) == 0, "round 1 READY sent");
    }
    check(wait_all_over(cs, DDZ_NUM_SEATS, 10000) == 1, "round 1 finishes with OVER on all 3 clients");
    check(cs[0].err_count == 0 && cs[1].err_count == 0 && cs[2].err_count == 0,
          "round 1 completes with zero errors");
    check(cs[0].rematch_req_count == 0 && cs[1].rematch_req_count == 0 && cs[2].rematch_req_count == 0,
          "initial READY before round 1 does not broadcast REMATCH_REQ");

    /* Verify server transitioned back to WAITING */
    printf("[rematch] probe server phase after OVER\n");
    check(tcp_probe_phase("127.0.0.1", TEST_REMATCH_PORT, &probe_phase, 2000) == 1,
          "TCP PROBE succeeds after OVER");
    check(probe_phase == DDZ_PHASE_WAITING, "server phase resets to DDZ_PHASE_WAITING after human winning PLAY");

    /* Rematch flow: staged READY + idempotency + REMATCH_REQ broadcast */
    printf("[rematch] staged rematch READY flow\n");
    reset_round_flags(cs, DDZ_NUM_SEATS);
    check(ddz_client_ready(cs[0].cli) == 0, "client 0 sends rematch READY");
    check(ddz_client_ready(cs[0].cli) == 0, "client 0 sends duplicate rematch READY");
    pump_all(cs, DDZ_NUM_SEATS, 120, 0);
    check(cs[0].err_count == 0 && cs[1].err_count == 0 && cs[2].err_count == 0,
          "no error (e.g. BAD_PHASE) after client 0 rematch READY");
    check(!cs[0].got_start && !cs[1].got_start && !cs[2].got_start,
          "round 2 does not start before all 3 clients READY");
    check(cs[0].rematch_req_count == 0,
          "client 0 does not receive its own REMATCH_REQ");
    check(cs[1].rematch_req_count == 1 && cs[1].rematch_req_seats[0] == 0 &&
          strcmp(cs[1].rematch_req_nicks[0], "Alice") == 0,
          "client 1 receives single REMATCH_REQ for seat 0 Alice");
    check(cs[2].rematch_req_count == 1 && cs[2].rematch_req_seats[0] == 0 &&
          strcmp(cs[2].rematch_req_nicks[0], "Alice") == 0,
          "client 2 receives single REMATCH_REQ for seat 0 Alice");

    check(ddz_client_ready(cs[1].cli) == 0, "client 1 sends rematch READY");
    pump_all(cs, DDZ_NUM_SEATS, 120, 0);
    check(cs[0].err_count == 0 && cs[1].err_count == 0 && cs[2].err_count == 0,
          "no error after client 1 rematch READY");
    check(!cs[0].got_start && !cs[1].got_start && !cs[2].got_start,
          "round 2 still waits for client 2 READY");
    check(cs[0].rematch_req_count == 1 && cs[0].rematch_req_seats[0] == 1 &&
          strcmp(cs[0].rematch_req_nicks[0], "Bob") == 0,
          "client 0 receives REMATCH_REQ for seat 1 Bob");
    check(cs[1].rematch_req_count == 1,
          "client 1 does not receive its own REMATCH_REQ");
    check(cs[2].rematch_req_count == 2 && cs[2].rematch_req_seats[1] == 1 &&
          strcmp(cs[2].rematch_req_nicks[1], "Bob") == 0,
          "client 2 receives REMATCH_REQ for seat 1 Bob");

    check(ddz_client_ready(cs[2].cli) == 0, "client 2 sends rematch READY");
    check(wait_all_started(cs, DDZ_NUM_SEATS, 3000) == 1,
          "round 2 starts (START + 17-card HAND + BID_TURN) for all 3 clients");
    check(cs[0].err_count == 0 && cs[1].err_count == 0 && cs[2].err_count == 0,
          "round 2 start produces zero errors");
    check(cs[0].rematch_req_count == 2 && cs[0].rematch_req_seats[1] == 2 &&
          strcmp(cs[0].rematch_req_nicks[1], "Carol") == 0,
          "client 0 receives REMATCH_REQ for seat 2 Carol before round 2 start");
    check(cs[1].rematch_req_count == 2 && cs[1].rematch_req_seats[1] == 2 &&
          strcmp(cs[1].rematch_req_nicks[1], "Carol") == 0,
          "client 1 receives REMATCH_REQ for seat 2 Carol before round 2 start");
    check(cs[2].rematch_req_count == 2,
          "client 2 does not receive its own REMATCH_REQ");

    /* Verify phase guard remains intact during BIDDING */
    printf("[rematch] verify READY rejected in BIDDING phase\n");
    check(ddz_client_ready(cs[0].cli) == 0, "client 0 sends READY during BIDDING");
    {
        DWORD start = GetTickCount();
        while ((int)(GetTickCount() - start) < 1500 && cs[0].err_count == 0) {
            process_events(cs, 0, 0);
            Sleep(5);
        }
    }
    check(cs[0].err_count == 1 && cs[0].last_err == DDZ_ERR_BAD_PHASE,
          "READY during BIDDING returns DDZ_ERR_BAD_PHASE");

    /* Clear error count before playing round 2 */
    cs[0].err_count = 0;
    cs[0].last_err = 0;

    /* Play round 2 to completion */
    printf("[rematch] play round 2 to completion\n");
    {
        /* Re-kick bidding in case BID_TURN was already buffered before wait_all_started returned */
        DWORD start = GetTickCount();
        int kicked = 0;
        while ((int)(GetTickCount() - start) < 10000) {
            int all_over = 1;
            if (!kicked) {
                kicked = 1;
                for (i = 0; i < DDZ_NUM_SEATS; ++i) {
                    if (ddz_client_turn(cs[i].cli) == ddz_client_my_seat(cs[i].cli) &&
                        ddz_client_phase(cs[i].cli) == DDZ_PHASE_BIDDING) {
                        DdzBotView v;
                        int score;
                        memset(&v, 0, sizeof(v));
                        v.seat = ddz_client_my_seat(cs[i].cli);
                        v.hand_n = ddz_client_hand(cs[i].cli, v.hand, DDZ_MAX_HAND);
                        v.landlord = -1;
                        score = ddz_bot_bid(&v, 0, 0);
                        ddz_client_bid(cs[i].cli, score);
                    }
                }
            }
            for (i = 0; i < DDZ_NUM_SEATS; ++i) {
                process_events(cs, i, 1);
                if (!cs[i].got_over) all_over = 0;
            }
            if (all_over) break;
            Sleep(5);
        }
        check(cs[0].got_over && cs[1].got_over && cs[2].got_over,
              "round 2 finishes with OVER on all 3 clients");
    }
    check(cs[0].err_count == 0 && cs[1].err_count == 0 && cs[2].err_count == 0,
          "round 2 completes with zero unexpected errors");

    /* Round 3 rematch */
    printf("[rematch] start round 3\n");
    reset_round_flags(cs, DDZ_NUM_SEATS);
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        check(ddz_client_ready(cs[i].cli) == 0, "round 3 READY sent");
    }
    check(wait_all_started(cs, DDZ_NUM_SEATS, 3000) == 1,
          "round 3 starts cleanly for all 3 clients");
    check(cs[0].err_count == 0 && cs[1].err_count == 0 && cs[2].err_count == 0,
          "round 3 start produces zero errors");

    /* Mid-game disconnect abort must reset rematch state */
    printf("[rematch] verify mid-game abort clears rematch broadcast flag\n");
    ddz_client_free(cs[2].cli);
    cs[2].cli = NULL;
    cs[2].connected = 0;
    pump_all(cs, 2, 120, 0);

    reset_round_flags(cs, DDZ_NUM_SEATS);
    cs[2].cli = ddz_client_new();
    check(cs[2].cli != NULL, "client 2 recreated after abort");
    if (cs[2].cli) {
        check(ddz_client_connect(cs[2].cli, "127.0.0.1", TEST_REMATCH_PORT, nicks[2]) == 0,
              "client 2 reconnects after abort");
    }
    check(wait_all_connected(cs, DDZ_NUM_SEATS, 3000) == 1, "all 3 clients connected after abort");
    check(ddz_client_ready(cs[0].cli) == 0, "client 0 sends READY after mid-game abort");
    pump_all(cs, DDZ_NUM_SEATS, 120, 0);
    check(cs[0].rematch_req_count == 0 && cs[1].rematch_req_count == 0 && cs[2].rematch_req_count == 0,
          "READY after mid-game abort does not broadcast REMATCH_REQ");

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (cs[i].cli) ddz_client_free(cs[i].cli);
    }
    ddz_server_stop(srv);
    ddz_server_free(srv);
    net_shutdown();

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
