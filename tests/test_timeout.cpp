/* ============================================================================
 *  test_timeout.cpp -- End-to-end TCP server-side turn timeout tests
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "ddz_server.h"
#include "ddz_client.h"
#include "ddz_rules.h"
#include "tcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_TIMEOUT_PORT_1 19551
#define TEST_TIMEOUT_PORT_2 19552
#define TEST_TIMEOUT_PORT_3 19553
#define TEST_TIMEOUT_PORT_4 19554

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
    int        start_count;
    int        redeal_count;
    int        bid_done_count;
    int        last_bid_seat;
    int        last_bid_score;
    int        bid_turn_count;
    int        last_bid_turn_seat;
    int        landlord_count;
    int        landlord_seat;
    int        turn_count;
    int        last_turn_seat;
    int        last_turn_lead;
    int        played_count;
    int        last_played_seat;
    int        last_played_n;
    int        last_played_card0;
    int        passed_count;
    int        last_passed_seat;
    int        over_count;
    int        err_count;
    int        last_err;
    int        hand_count;
} ClientSpy;

static void reset_spy_events(ClientSpy* sp, int n)
{
    int i;
    for (i = 0; i < n; ++i) {
        sp[i].start_count = 0;
        sp[i].redeal_count = 0;
        sp[i].bid_done_count = 0;
        sp[i].last_bid_seat = -1;
        sp[i].last_bid_score = -1;
        sp[i].bid_turn_count = 0;
        sp[i].last_bid_turn_seat = -1;
        sp[i].landlord_count = 0;
        sp[i].landlord_seat = -1;
        sp[i].turn_count = 0;
        sp[i].last_turn_seat = -1;
        sp[i].last_turn_lead = -1;
        sp[i].played_count = 0;
        sp[i].last_played_seat = -1;
        sp[i].last_played_n = 0;
        sp[i].last_played_card0 = -1;
        sp[i].passed_count = 0;
        sp[i].last_passed_seat = -1;
        sp[i].over_count = 0;
        sp[i].err_count = 0;
        sp[i].last_err = 0;
        sp[i].hand_count = 0;
    }
}

static void poll_spy(ClientSpy* sp)
{
    DdzEvent ev[32];
    int n, i;
    if (!sp || !sp->cli) return;
    n = ddz_client_poll(sp->cli, ev, 32);
    if (n <= 0) return;

    for (i = 0; i < n; ++i) {
        DdzEvent* e = &ev[i];
        switch (e->type) {
        case DDZ_EV_CONNECTED:
            sp->connected = 1;
            break;
        case DDZ_EV_START:
            ++sp->start_count;
            break;
        case DDZ_EV_REDEAL:
            ++sp->redeal_count;
            break;
        case DDZ_EV_HAND:
            ++sp->hand_count;
            break;
        case DDZ_EV_BID_DONE:
            ++sp->bid_done_count;
            sp->last_bid_seat = e->seat;
            sp->last_bid_score = e->value;
            break;
        case DDZ_EV_BID_TURN:
            ++sp->bid_turn_count;
            sp->last_bid_turn_seat = e->seat;
            break;
        case DDZ_EV_LANDLORD:
            ++sp->landlord_count;
            sp->landlord_seat = e->seat;
            break;
        case DDZ_EV_TURN:
            ++sp->turn_count;
            sp->last_turn_seat = e->seat;
            sp->last_turn_lead = e->lead;
            break;
        case DDZ_EV_PLAYED:
            ++sp->played_count;
            sp->last_played_seat = e->seat;
            sp->last_played_n = e->ncards;
            sp->last_played_card0 = (e->ncards > 0) ? e->cards[0] : -1;
            break;
        case DDZ_EV_PASSED:
            ++sp->passed_count;
            sp->last_passed_seat = e->seat;
            break;
        case DDZ_EV_OVER:
            ++sp->over_count;
            break;
        case DDZ_EV_ERROR:
            ++sp->err_count;
            sp->last_err = e->value;
            break;
        default:
            break;
        }
    }
}

static void pump_spies(ClientSpy* sp, int n, int duration_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < duration_ms) {
        int i;
        for (i = 0; i < n; ++i) poll_spy(&sp[i]);
        Sleep(5);
    }
}

static int wait_connected(ClientSpy* sp, int n, int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        int i, all = 1;
        for (i = 0; i < n; ++i) {
            poll_spy(&sp[i]);
            if (!sp[i].connected) all = 0;
        }
        if (all) return 1;
        Sleep(5);
    }
    return 0;
}

static int wait_bid_turn(ClientSpy* sp, int n, int seat, int target_count, int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        int i, ok = 1;
        for (i = 0; i < n; ++i) {
            poll_spy(&sp[i]);
            if (sp[i].bid_turn_count < target_count || sp[i].last_bid_turn_seat != seat) {
                ok = 0;
            }
        }
        if (ok) return 1;
        Sleep(5);
    }
    return 0;
}

static int wait_play_turn(ClientSpy* sp, int n, int seat, int target_count, int timeout_ms)
{
    DWORD start = GetTickCount();
    while ((int)(GetTickCount() - start) < timeout_ms) {
        int i, ok = 1;
        for (i = 0; i < n; ++i) {
            poll_spy(&sp[i]);
            if (sp[i].turn_count < target_count || sp[i].last_turn_seat != seat) {
                ok = 0;
            }
        }
        if (ok) return 1;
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

static int find_unowned_card(DdzClient* cli)
{
    int hand[DDZ_MAX_HAND];
    int hn = ddz_client_hand(cli, hand, DDZ_MAX_HAND);
    int c, i;
    for (c = 0; c < DDZ_NUM_CARDS; ++c) {
        int owned = 0;
        for (i = 0; i < hn; ++i) {
            if (hand[i] == c) { owned = 1; break; }
        }
        if (!owned) return c;
    }
    return -1;
}

static void test_3_humans_timeouts(void)
{
    DdzServerConfig cfg;
    DdzServer* srv = NULL;
    ClientSpy sp[DDZ_NUM_SEATS];
    const char* nicks[DDZ_NUM_SEATS] = {"P0", "P1", "P2"};
    int i;

    printf("[timeout] 3-human bidding, lead, follow, error-no-reset, final-card\n");
    memset(sp, 0, sizeof(sp));
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_TIMEOUT_PORT_1;
    cfg.bot_seats = 0;
    cfg.first_bidder = 0;
    cfg.seed = 987654u;
    cfg.bid_timeout_ms = 250;
    cfg.play_timeout_ms = 250;

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "server 1 created");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "server 1 started");
    Sleep(30);

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        sp[i].cli = ddz_client_new();
        check(sp[i].cli != NULL, "client created");
        if (sp[i].cli) {
            check(ddz_client_connect(sp[i].cli, "127.0.0.1", TEST_TIMEOUT_PORT_1, nicks[i]) == 0,
                  "client connects");
            check(wait_connected(sp, i + 1, 3000) == 1, "client connected in seat order");
        }
    }
    check(wait_connected(sp, DDZ_NUM_SEATS, 3000) == 1, "all 3 connected");

    /* Scenario 4a: 3 bidding timeouts -> REDEAL */
    reset_spy_events(sp, DDZ_NUM_SEATS);
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        ddz_client_ready(sp[i].cli);
    }
    {
        DWORD start = GetTickCount();
        int got_redeal = 0;
        while ((int)(GetTickCount() - start) < 3000) {
            int ok = 1;
            for (i = 0; i < DDZ_NUM_SEATS; ++i) {
                poll_spy(&sp[i]);
                if (sp[i].redeal_count < 1 || sp[i].start_count < 2 || sp[i].bid_turn_count < 4) {
                    ok = 0;
                }
            }
            if (ok) { got_redeal = 1; break; }
            Sleep(5);
        }
        check(got_redeal == 1, "3 bidding timeouts trigger REDEAL and restart bidding");
        check(sp[0].bid_done_count >= 3, "BID_DONE emitted on bidding timeouts");
    }

    /* Scenario 4b: Seat 0 bids 1, seats 1 & 2 timeout -> Seat 0 becomes landlord */
    {
        int turn_seat = ddz_client_turn(sp[0].cli);
        if (turn_seat >= 0 && turn_seat < DDZ_NUM_SEATS) {
            ddz_client_bid(sp[turn_seat].cli, 1);
        }
        check(wait_play_turn(sp, DDZ_NUM_SEATS, turn_seat, 1, 3000) == 1,
              "1 bid + 2 bid timeouts assign landlord and start play TURN");
        check(sp[0].landlord_count >= 1 && sp[0].landlord_seat == turn_seat,
              "LANDLORD event matches bidder");
        check(sp[0].last_turn_lead == 1, "landlord first TURN has lead=1");
    }

    /* Scenario 2: Lead play timeout -> auto PASS (no cards played), lead transfers to next seat */
    {
        int ll = sp[0].landlord_seat;
        int s1 = (ll + 1) % DDZ_NUM_SEATS;
        int s2 = (ll + 2) % DDZ_NUM_SEATS;
        int ll_hand[DDZ_MAX_HAND];
        int cur_turn_cnt = sp[0].turn_count;
        int cur_play_cnt = sp[0].played_count;
        int cur_pass_cnt = sp[0].passed_count;
        int cur_hand_cnt = sp[ll].hand_count;

        check(wait_play_turn(sp, DDZ_NUM_SEATS, s1, cur_turn_cnt + 1, 2000) == 1,
              "lead timeout advances TURN to next seat");
        check(sp[0].passed_count == cur_pass_cnt + 1 && sp[0].last_passed_seat == ll,
              "lead timeout emits PASSED for landlord");
        check(sp[0].played_count == cur_play_cnt, "lead timeout does not emit PLAYED");
        check(sp[0].last_turn_lead == 1, "next seat after lead timeout receives lead=1");
        check(ddz_client_count(sp[0].cli, ll) == 20, "landlord COUNT remains 20 after lead timeout");
        check(sp[ll].hand_count == cur_hand_cnt && ddz_client_hand(sp[ll].cli, ll_hand, DDZ_MAX_HAND) == 20,
              "landlord HAND remains 20 cards after lead timeout");

        /* Consecutive lead timeout: s1 also times out -> lead transfers to s2 */
        check(wait_play_turn(sp, DDZ_NUM_SEATS, s2, cur_turn_cnt + 2, 2000) == 1,
              "consecutive lead timeout advances TURN to s2");
        check(sp[0].passed_count == cur_pass_cnt + 2 && sp[0].last_passed_seat == s1,
              "consecutive lead timeout emits PASSED for s1");
        check(sp[0].played_count == cur_play_cnt, "consecutive lead timeout does not emit PLAYED");
        check(sp[0].last_turn_lead == 1, "s2 receives lead=1 after consecutive lead timeout");
    }

    /* Scenario 1: s2 plays 1 card, then two follow play timeouts -> auto PASS x2 -> lead returns to s2 */
    {
        int ll = sp[0].landlord_seat;
        int s1 = (ll + 1) % DDZ_NUM_SEATS;
        int s2 = (ll + 2) % DDZ_NUM_SEATS;
        int s2_hand[DDZ_MAX_HAND];
        int s2_n = ddz_client_hand(sp[s2].cli, s2_hand, DDZ_MAX_HAND);
        int t_cnt = sp[0].turn_count;
        int p_cnt = sp[0].passed_count;
        int pl_cnt = sp[0].played_count;

        check(s2_n == 17, "s2 has 17 cards before playing");
        ddz_client_play(sp[s2].cli, &s2_hand[0], 1);
        check(wait_play_turn(sp, DDZ_NUM_SEATS, ll, t_cnt + 1, 2000) == 1,
              "s2 play advances TURN to landlord");
        check(sp[0].played_count == pl_cnt + 1, "s2 play emits PLAYED");
        check(sp[0].last_turn_lead == 0, "landlord follow TURN has lead=0");

        check(wait_play_turn(sp, DDZ_NUM_SEATS, s1, t_cnt + 2, 2000) == 1,
              "first follow timeout advances TURN to s1");
        check(sp[0].passed_count == p_cnt + 1 && sp[0].last_passed_seat == ll,
              "first follow timeout emits PASSED for landlord");
        check(sp[0].last_turn_lead == 0, "s1 TURN still has lead=0");

        check(wait_play_turn(sp, DDZ_NUM_SEATS, s2, t_cnt + 3, 2000) == 1,
              "second follow timeout returns TURN to s2");
        check(sp[0].passed_count == p_cnt + 2 && sp[0].last_passed_seat == s1,
              "second follow timeout emits PASSED for s1");
        check(sp[0].last_turn_lead == 1, "TURN back to s2 has lead=1");

        /* Have s2 pass lead to landlord via manual play + passes, or have s2 timeout to ll */
        check(wait_play_turn(sp, DDZ_NUM_SEATS, ll, t_cnt + 4, 2000) == 1,
              "s2 lead timeout transfers lead=1 back to landlord");
    }

    /* Scenario 7: Landlord plays down to 1 card (with farmers passing), then times out on final card -> PASS, no OVER */
    {
        int ll = sp[0].landlord_seat;
        int s1 = (ll + 1) % DDZ_NUM_SEATS;
        int s2 = (ll + 2) % DDZ_NUM_SEATS;
        int step_idx;

        for (step_idx = 0; step_idx < 19; ++step_idx) {
            int ll_hand[DDZ_MAX_HAND];
            int hn = ddz_client_hand(sp[ll].cli, ll_hand, DDZ_MAX_HAND);
            int cur_t = sp[0].turn_count;
            if (hn <= 1) break;
            ddz_client_play(sp[ll].cli, &ll_hand[0], 1);
            if (!wait_play_turn(sp, DDZ_NUM_SEATS, s1, cur_t + 1, 2000)) break;
            ddz_client_pass(sp[s1].cli);
            if (!wait_play_turn(sp, DDZ_NUM_SEATS, s2, cur_t + 2, 2000)) break;
            ddz_client_pass(sp[s2].cli);
            if (!wait_play_turn(sp, DDZ_NUM_SEATS, ll, cur_t + 3, 2000)) break;
        }

        check(ddz_client_count(sp[0].cli, ll) == 1, "landlord reduced to final 1 card");

        /* Do nothing on landlord's final card: timeout should PASS (not auto-play or end round) */
        {
            int cur_t = sp[0].turn_count;
            int cur_play = sp[0].played_count;
            int cur_pass = sp[0].passed_count;
            int probe_phase = -1;

            check(wait_play_turn(sp, DDZ_NUM_SEATS, s1, cur_t + 1, 2000) == 1,
                  "final-card lead timeout advances TURN to s1");
            check(sp[0].passed_count == cur_pass + 1 && sp[0].last_passed_seat == ll,
                  "final-card lead timeout emits PASSED for landlord");
            check(sp[0].played_count == cur_play, "final-card lead timeout does not auto-play");
            check(sp[0].over_count == 0, "final-card lead timeout does not emit OVER");
            check(ddz_client_count(sp[0].cli, ll) == 1, "landlord still holds 1 card after timeout PASS");
            check(sp[0].last_turn_lead == 1, "s1 receives lead=1 after landlord final-card timeout PASS");
            check(tcp_probe_phase("127.0.0.1", TEST_TIMEOUT_PORT_1, &probe_phase, 2000) == 1 &&
                  probe_phase == DDZ_PHASE_PLAYING,
                  "server stays in DDZ_PHASE_PLAYING after final-card timeout PASS");
        }
    }

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (sp[i].cli) ddz_client_free(sp[i].cli);
    }
    ddz_server_stop(srv);
    ddz_server_free(srv);
}

static void test_invalid_cmd_does_not_reset_timer(void)
{
    DdzServerConfig cfg;
    DdzServer* srv = NULL;
    ClientSpy sp[DDZ_NUM_SEATS];
    const char* nicks[DDZ_NUM_SEATS] = {"A", "B", "C"};
    int i;

    printf("[timeout] invalid command does not reset turn timer\n");
    memset(sp, 0, sizeof(sp));
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_TIMEOUT_PORT_2;
    cfg.bot_seats = 0;
    cfg.first_bidder = 0;
    cfg.seed = 20250505u;
    cfg.bid_timeout_ms = -1;
    cfg.play_timeout_ms = 600;

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "server 2 created");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "server 2 started");
    Sleep(30);

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        sp[i].cli = ddz_client_new();
        if (sp[i].cli) {
            ddz_client_connect(sp[i].cli, "127.0.0.1", TEST_TIMEOUT_PORT_2, nicks[i]);
            wait_connected(sp, i + 1, 3000);
        }
    }
    check(wait_connected(sp, DDZ_NUM_SEATS, 3000) == 1, "server 2 clients connected");

    for (i = 0; i < DDZ_NUM_SEATS; ++i) ddz_client_ready(sp[i].cli);
    check(wait_bid_turn(sp, DDZ_NUM_SEATS, 0, 1, 2000) == 1, "bidding started");
    ddz_client_bid(sp[0].cli, 3);
    check(wait_play_turn(sp, DDZ_NUM_SEATS, 0, 1, 2000) == 1, "seat 0 leads");

    {
        DWORD t0 = GetTickCount();
        int bad_card = find_unowned_card(sp[0].cli);
        int cur_t = sp[0].turn_count;
        int got_err = 0;
        DWORD err_start;

        Sleep(350);
        err_start = GetTickCount();
        ddz_client_play(sp[0].cli, &bad_card, 1);

        while ((int)(GetTickCount() - err_start) < 150) {
            poll_spy(&sp[0]);
            if (sp[0].err_count > 0) { got_err = 1; break; }
            Sleep(5);
        }
        check(got_err == 1 && sp[0].last_err == DDZ_ERR_CARD_NOT_OWNED,
              "invalid play returns DDZ_ERR_CARD_NOT_OWNED");

        /* Original 600ms timer from t0 should fire before t0 + 820ms (reset would take 950ms+) */
        check(wait_play_turn(sp, DDZ_NUM_SEATS, 1, cur_t + 1, 470) == 1,
              "turn still times out on original deadline without reset");
        check(sp[0].passed_count == 1 && sp[0].played_count == 0 && sp[0].last_turn_lead == 1,
              "timeout emits PASSED and transfers lead=1 without playing cards");
        {
            DWORD total_dt = GetTickCount() - t0;
            check(total_dt < 850u, "timeout elapsed < 850ms proving timer was not reset");
        }
    }

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (sp[i].cli) ddz_client_free(sp[i].cli);
    }
    ddz_server_stop(srv);
    ddz_server_free(srv);
}

static void test_human_timeout_hands_off_to_bot(void)
{
    DdzServerConfig cfg;
    DdzServer* srv = NULL;
    ClientSpy sp[1];

    printf("[timeout] human timeout hands turn to bot\n");
    memset(sp, 0, sizeof(sp));
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_TIMEOUT_PORT_3;
    cfg.bot_seats = 6; /* seats 1 & 2 are bots */
    cfg.first_bidder = 0;
    cfg.seed = 424242u;
    cfg.bid_timeout_ms = 250;
    cfg.play_timeout_ms = 250;

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "server 3 created");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "server 3 started");
    Sleep(30);

    sp[0].cli = ddz_client_new();
    check(sp[0].cli != NULL, "human client created");
    check(ddz_client_connect(sp[0].cli, "127.0.0.1", TEST_TIMEOUT_PORT_3, "Solo") == 0,
          "human connects");
    check(wait_connected(sp, 1, 3000) == 1, "human connected");

    ddz_client_ready(sp[0].cli);
    check(wait_bid_turn(sp, 1, 0, 1, 2000) == 1, "human gets first bid turn");

    /* Human bids 3 immediately so human leads, then human times out and Bot2 takes turn */
    ddz_client_bid(sp[0].cli, 3);
    check(wait_play_turn(sp, 1, 0, 1, 2000) == 1, "human leads in PLAYING");

    /* Wait for human timeout (250ms) -> PASS, turn passes to seat 1 (Bot2) with lead=1 */
    check(wait_play_turn(sp, 1, 1, 2, 2000) == 1,
          "human lead timeout advances turn to bot seat 1");
    check(sp[0].passed_count == 1 && sp[0].played_count == 0 && sp[0].last_turn_lead == 1,
          "human lead timeout emits PASSED and gives bot seat 1 lead=1");

    /* Now wait for Bot2 to act (1000..5000ms) -> Bot2 plays and turn moves to seat 2 with lead=0 */
    check(wait_play_turn(sp, 1, 2, 3, 7000) == 1,
          "bot seat 1 acts normally after human timeout");
    check(sp[0].played_count == 1 && sp[0].last_played_seat == 1 && sp[0].last_turn_lead == 0,
          "bot seat 1 plays card as lead and advances to seat 2 with lead=0");

    ddz_client_free(sp[0].cli);
    ddz_server_stop(srv);
    ddz_server_free(srv);
}

static void test_disabled_timeouts(void)
{
    DdzServerConfig cfg;
    DdzServer* srv = NULL;
    ClientSpy sp[DDZ_NUM_SEATS];
    const char* nicks[DDZ_NUM_SEATS] = {"X", "Y", "Z"};
    int i;

    printf("[timeout] disabled timeouts (-1) do not auto-act\n");
    memset(sp, 0, sizeof(sp));
    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_TIMEOUT_PORT_4;
    cfg.bot_seats = 0;
    cfg.first_bidder = 0;
    cfg.seed = 77777u;
    cfg.bid_timeout_ms = -1;
    cfg.play_timeout_ms = -1;

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "server 4 created");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "server 4 started");
    Sleep(30);

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        sp[i].cli = ddz_client_new();
        if (sp[i].cli) {
            ddz_client_connect(sp[i].cli, "127.0.0.1", TEST_TIMEOUT_PORT_4, nicks[i]);
            wait_connected(sp, i + 1, 3000);
        }
    }
    check(wait_connected(sp, DDZ_NUM_SEATS, 3000) == 1, "server 4 clients connected");

    for (i = 0; i < DDZ_NUM_SEATS; ++i) ddz_client_ready(sp[i].cli);
    check(wait_bid_turn(sp, DDZ_NUM_SEATS, 0, 1, 2000) == 1, "bidding started on server 4");

    pump_spies(sp, DDZ_NUM_SEATS, 400);
    check(sp[0].bid_done_count == 0 && ddz_client_turn(sp[0].cli) == 0,
          "no auto-bid after 400ms when bid_timeout_ms == -1");

    ddz_client_bid(sp[0].cli, 3);
    check(wait_play_turn(sp, DDZ_NUM_SEATS, 0, 1, 2000) == 1, "playing started on server 4");

    pump_spies(sp, DDZ_NUM_SEATS, 400);
    check(sp[0].played_count == 0 && sp[0].passed_count == 0 &&
          ddz_client_turn(sp[0].cli) == 0,
          "no auto-play after 400ms when play_timeout_ms == -1");

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        if (sp[i].cli) ddz_client_free(sp[i].cli);
    }
    ddz_server_stop(srv);
    ddz_server_free(srv);
}

int main(void)
{
    if (net_init() != 0) {
        printf("net_init failed\n");
        return 1;
    }

    test_3_humans_timeouts();
    test_invalid_cmd_does_not_reset_timer();
    test_human_timeout_hands_off_to_bot();
    test_disabled_timeouts();

    net_shutdown();

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
