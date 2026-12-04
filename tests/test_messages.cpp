/* ============================================================================
 *  test_messages.cpp -- Compile-time preset messages, server validation &
 *                       role-filtered GLOBAL/FARMERS broadcast tests
 * ========================================================================== */
#include <winsock2.h>
#include <windows.h>

#include "ddz_server.h"
#include "ddz_client.h"
#include "messages.h"
#include "tcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_MSG_PORT_1 19571
#define TEST_MSG_PORT_2 19572
#define TEST_MSG_PORT_3 19573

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

static void test_preset_catalog(void)
{
    int cnt, i, j;

    printf("[messages] compile-time preset catalog\n");
    cnt = ddz_messages_count();
    check(cnt >= 8, "at least 8 compile-time preset messages");

    for (i = 0; i < cnt; ++i) {
        const DdzPresetMessage* m = ddz_messages_at(i);
        check(m != NULL && m->id > 0 && m->text != NULL && m->text[0] != '\0',
              "preset message has valid positive id and non-empty UTF-8 text");
        check(strlen(m->text) < DDZ_TEXT_LEN,
              "preset message text fits inside DDZ_TEXT_LEN");
        check(ddz_messages_is_valid_id(m->id) == 1, "is_valid_id returns 1");
        check(ddz_messages_find(m->id) == m, "find returns matching entry");
        check(ddz_messages_text(m->id) == m->text, "text returns matching string");
        for (j = i + 1; j < cnt; ++j) {
            const DdzPresetMessage* m2 = ddz_messages_at(j);
            check(m2 && m->id != m2->id, "preset message ids are unique");
        }
    }

    check(ddz_messages_at(-1) == NULL && ddz_messages_at(cnt) == NULL,
          "out-of-range at() returns NULL");
    check(ddz_messages_is_valid_id(0) == 0 && ddz_messages_is_valid_id(-5) == 0 &&
          ddz_messages_is_valid_id(99999) == 0,
          "invalid message ids return 0");
    check(ddz_messages_text(99999) == NULL, "invalid message id text() returns NULL");
}

typedef struct {
    DdzClient* cli;
    int        connected;
    int        my_seat;
    int        phase;
    int        landlord;
    int        turn;
    int        msg_count;
    int        msg_seat[32];
    int        msg_id[32];
    int        msg_scope[32];
    char       msg_text[32][DDZ_TEXT_LEN];
    int        err_count;
    int        last_err;
} MsgSpy;

static void reset_spy_events(MsgSpy* sp)
{
    sp->msg_count = 0;
    sp->err_count = 0;
    sp->last_err = 0;
}

static void poll_msg_spy(MsgSpy* sp)
{
    DdzEvent ev[32];
    int n, i;
    if (!sp || !sp->cli) return;
    n = ddz_client_poll(sp->cli, ev, 32);
    if (n <= 0) return;
    for (i = 0; i < n; ++i) {
        if (ev[i].type == DDZ_EV_CONNECTED) {
            sp->connected = 1;
            sp->my_seat = ev[i].seat;
        } else if (ev[i].type == DDZ_EV_START) {
            sp->phase = DDZ_PHASE_BIDDING;
            sp->landlord = -1;
        } else if (ev[i].type == DDZ_EV_LANDLORD) {
            sp->landlord = ev[i].seat;
        } else if (ev[i].type == DDZ_EV_TURN) {
            sp->phase = DDZ_PHASE_PLAYING;
            sp->turn = ev[i].seat;
        } else if (ev[i].type == DDZ_EV_MSG) {
            if (sp->msg_count < 32) {
                int idx = sp->msg_count++;
                sp->msg_seat[idx] = ev[i].seat;
                sp->msg_id[idx] = ev[i].value;
                sp->msg_scope[idx] = ev[i].scope;
                snprintf(sp->msg_text[idx], DDZ_TEXT_LEN, "%s", ev[i].text);
            }
        } else if (ev[i].type == DDZ_EV_ERROR) {
            ++sp->err_count;
            sp->last_err = ev[i].value;
        }
    }
}

static int wait_cond_3(MsgSpy* sp, int (*pred)(const MsgSpy*), int timeout_ms)
{
    DWORD t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < timeout_ms) {
        int i;
        for (i = 0; i < DDZ_NUM_SEATS; ++i) poll_msg_spy(&sp[i]);
        if (pred(sp)) return 1;
        Sleep(5);
    }
    return 0;
}

static int wait_one_connected(MsgSpy* sp, int timeout_ms)
{
    DWORD t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < timeout_ms) {
        poll_msg_spy(sp);
        if (sp->connected) return 1;
        Sleep(5);
    }
    return 0;
}

static int all_connected(const MsgSpy* sp)
{
    return sp[0].connected && sp[1].connected && sp[2].connected;
}

static int all_bidding(const MsgSpy* sp)
{
    return sp[0].phase == DDZ_PHASE_BIDDING &&
           sp[1].phase == DDZ_PHASE_BIDDING &&
           sp[2].phase == DDZ_PHASE_BIDDING;
}

static int all_playing_with_ll(const MsgSpy* sp)
{
    return sp[0].phase == DDZ_PHASE_PLAYING &&
           sp[1].phase == DDZ_PHASE_PLAYING &&
           sp[2].phase == DDZ_PHASE_PLAYING &&
           sp[0].landlord >= 0 &&
           sp[1].landlord == sp[0].landlord &&
           sp[2].landlord == sp[0].landlord;
}

static void pump_until_pong(NetConn* raw, char lines[][DDZ_LINE_MAX + 1],
                            int* out_n, int max_lines, int timeout_ms)
{
    DWORD t0 = GetTickCount();
    char line[DDZ_LINE_MAX + 1];
    *out_n = 0;
    net_send_line(raw, "PING");
    while ((int)(GetTickCount() - t0) < timeout_ms) {
        int r;
        net_send_pending(raw);
        r = net_recv_line(raw, line, sizeof(line));
        if (r > 0) {
            if (strcmp(line, "PONG") == 0) break;
            if (*out_n < max_lines) {
                snprintf(lines[*out_n], DDZ_LINE_MAX + 1, "%s", line);
                ++(*out_n);
            }
        }
        Sleep(5);
    }
}

static void test_raw_validation(void)
{
    DdzServerConfig cfg;
    DdzServer* srv;
    NetConn* raw;
    char lines[32][DDZ_LINE_MAX + 1];
    int n = 0, i;
    int got_1003 = 0, got_1005 = 0;
    int cnt_1002 = 0, cnt_2006 = 0;

    printf("[messages] raw TCP validation (NOT_JOINED / BAD_PHASE / BAD_COMMAND / BAD_MSG_ID)\n");

    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_MSG_PORT_1;
    cfg.bot_seats = 0;
    cfg.first_bidder = 0;
    cfg.seed = 4242u;
    cfg.bid_timeout_ms = -1;
    cfg.play_timeout_ms = -1;

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "validation server created");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "validation server started");
    Sleep(30);

    raw = net_connect("127.0.0.1", TEST_MSG_PORT_1);
    check(raw != NULL, "raw client connected");
    if (raw) {
        /* 1. Before JOIN -> ERR 1003 NOT_JOINED */
        net_send_line(raw, "MSG 1 GLOBAL");
        pump_until_pong(raw, lines, &n, 32, 1500);
        for (i = 0; i < n; ++i) {
            if (strcmp(lines[i], "ERR 1003 NOT_JOINED") == 0) got_1003 = 1;
        }
        check(got_1003 == 1, "MSG before JOIN returns ERR 1003 NOT_JOINED");

        /* 2. After JOIN in WAITING phase -> malformed vs BAD_PHASE */
        net_send_line(raw, "JOIN Tester");
        net_send_line(raw, "MSG");
        net_send_line(raw, "MSG 1");
        net_send_line(raw, "MSG abc GLOBAL");
        net_send_line(raw, "MSG 1 EVERYONE");
        net_send_line(raw, "MSG 1 global");
        net_send_line(raw, "MSG 1 GLOBAL EXTRA");
        net_send_line(raw, "MSG 1 GLOBAL");
        net_send_line(raw, "MSG 1 FARMERS");
        pump_until_pong(raw, lines, &n, 32, 1500);

        for (i = 0; i < n; ++i) {
            if (strcmp(lines[i], "ERR 1002 BAD_COMMAND") == 0) ++cnt_1002;
            else if (strcmp(lines[i], "ERR 1005 BAD_PHASE") == 0) ++got_1005;
        }
        check(cnt_1002 == 6, "malformed MSG commands return ERR 1002 BAD_COMMAND");
        check(got_1005 == 2, "MSG in WAITING phase returns ERR 1005 BAD_PHASE");
        net_close(raw);
    }

    /* Unknown msg_id in BIDDING phase checked below; also verify raw invalid IDs don't drop conn */
    (void)cnt_2006;

    ddz_server_stop(srv);
    ddz_server_free(srv);
}

static void test_role_filtering_and_bidding(void)
{
    DdzServerConfig cfg;
    DdzServer* srv;
    MsgSpy sp[DDZ_NUM_SEATS];
    NetConn* ll_raw = NULL;
    const DdzPresetMessage* p1 = ddz_messages_at(0);
    const DdzPresetMessage* p2 = ddz_messages_at(1);
    const DdzPresetMessage* p3 = ddz_messages_at(5);
    int i;
    DWORD t0;
    char lines[64][DDZ_LINE_MAX + 1];
    int n_lines = 0;
    int got_ll_global = 0;
    int got_ll_2007 = 0;
    int got_f1_global = 0;
    int ll_saw_farmers = 0;
    int got_2006 = 0;

    printf("[messages] 3-player BIDDING + PLAYING GLOBAL/FARMERS filtering\n");

    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_MSG_PORT_2;
    cfg.bot_seats = 0;
    cfg.first_bidder = 0;
    cfg.seed = 7777u;
    cfg.bid_timeout_ms = -1;
    cfg.play_timeout_ms = -1;

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "role-filter test server created");
    if (!srv) return;
    check(ddz_server_start_async(srv) == 0, "role-filter test server started");
    Sleep(30);

    /* Part A: 3 DdzClients test BIDDING phase (GLOBAL ok, FARMERS forbidden) */
    memset(sp, 0, sizeof(sp));
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        char nick[32];
        snprintf(nick, sizeof(nick), "Player%d", i);
        sp[i].cli = ddz_client_new();
        sp[i].my_seat = -1;
        sp[i].landlord = -1;
        sp[i].turn = -1;
        check(ddz_client_connect(sp[i].cli, "127.0.0.1", TEST_MSG_PORT_2, nick) == 0,
              "client connects");
        check(wait_one_connected(&sp[i], 3000) == 1, "client connected in seat order");
    }
    check(wait_cond_3(sp, all_connected, 3000) == 1, "all 3 clients connected");
    for (i = 0; i < DDZ_NUM_SEATS; ++i) ddz_client_ready(sp[i].cli);
    check(wait_cond_3(sp, all_bidding, 3000) == 1, "all 3 clients entered BIDDING");

    /* Invalid msg_id during BIDDING -> ERR 2006 BAD_MSG_ID */
    reset_spy_events(&sp[0]);
    reset_spy_events(&sp[1]);
    reset_spy_events(&sp[2]);
    check(ddz_client_send_msg(sp[0].cli, 99999, DDZ_MSG_SCOPE_GLOBAL) == 0, "send unknown msg_id");
    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 1000) {
        for (i = 0; i < DDZ_NUM_SEATS; ++i) poll_msg_spy(&sp[i]);
        if (sp[0].err_count >= 1) break;
        Sleep(5);
    }
    check(sp[0].err_count == 1 && sp[0].last_err == DDZ_ERR_BAD_MSG_ID,
          "unknown msg_id returns ERR 2006 BAD_MSG_ID");
    check(sp[0].msg_count == 0 && sp[1].msg_count == 0 && sp[2].msg_count == 0,
          "unknown msg_id broadcasts nothing");

    /* Invalid client scope rejected locally */
    check(ddz_client_send_msg(sp[0].cli, p1->id, 99) < 0,
          "ddz_client_send_msg rejects invalid local scope");

    /* FARMERS during BIDDING (landlord undecided) -> ERR 2007 FORBIDDEN_SCOPE */
    reset_spy_events(&sp[1]);
    check(ddz_client_send_msg(sp[1].cli, p1->id, DDZ_MSG_SCOPE_FARMERS) == 0,
          "send FARMERS during BIDDING");
    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 1000) {
        for (i = 0; i < DDZ_NUM_SEATS; ++i) poll_msg_spy(&sp[i]);
        if (sp[1].err_count >= 1) break;
        Sleep(5);
    }
    check(sp[1].err_count == 1 && sp[1].last_err == DDZ_ERR_FORBIDDEN_SCOPE,
          "FARMERS before landlord returns ERR 2007 FORBIDDEN_SCOPE");
    check(sp[0].msg_count == 0 && sp[1].msg_count == 0 && sp[2].msg_count == 0,
          "forbidden FARMERS during BIDDING broadcasts nothing");

    /* GLOBAL during BIDDING -> all 3 receive */
    check(ddz_client_send_msg(sp[2].cli, p1->id, DDZ_MSG_SCOPE_GLOBAL) == 0,
          "send GLOBAL during BIDDING");
    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 1500) {
        for (i = 0; i < DDZ_NUM_SEATS; ++i) poll_msg_spy(&sp[i]);
        if (sp[0].msg_count >= 1 && sp[1].msg_count >= 1 && sp[2].msg_count >= 1) break;
        Sleep(5);
    }
    check(sp[0].msg_count == 1 && sp[1].msg_count == 1 && sp[2].msg_count == 1,
          "GLOBAL during BIDDING delivered to all 3 seats");
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        check(sp[i].msg_seat[0] == 2 && sp[i].msg_id[0] == p1->id &&
              sp[i].msg_scope[0] == DDZ_MSG_SCOPE_GLOBAL &&
              strcmp(sp[i].msg_text[0], p1->text) == 0,
              "BIDDING GLOBAL event maps preset id to exact UTF-8 text");
    }

    /* Seat 0 bids 3 -> becomes landlord */
    check(ddz_client_bid(sp[0].cli, 3) == 0, "seat 0 bids 3");
    check(wait_cond_3(sp, all_playing_with_ll, 3000) == 1,
          "all 3 enter PLAYING with seat 0 as landlord");
    check(sp[0].landlord == 0, "seat 0 is landlord");

    /* Landlord tries FARMERS via DdzClient -> ERR 2007 FORBIDDEN_SCOPE */
    for (i = 0; i < DDZ_NUM_SEATS; ++i) reset_spy_events(&sp[i]);
    check(ddz_client_send_msg(sp[0].cli, p2->id, DDZ_MSG_SCOPE_FARMERS) == 0,
          "landlord sends FARMERS");
    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 1000) {
        for (i = 0; i < DDZ_NUM_SEATS; ++i) poll_msg_spy(&sp[i]);
        if (sp[0].err_count >= 1) break;
        Sleep(5);
    }
    check(sp[0].err_count == 1 && sp[0].last_err == DDZ_ERR_FORBIDDEN_SCOPE,
          "landlord FARMERS rejected with ERR 2007 FORBIDDEN_SCOPE");
    check(sp[0].msg_count == 0 && sp[1].msg_count == 0 && sp[2].msg_count == 0,
          "landlord FARMERS broadcasts nothing");
    check(sp[0].turn == 0 && sp[0].phase == DDZ_PHASE_PLAYING,
          "rejected MSG leaves game turn and phase untouched");

    /* Farmer 1 sends FARMERS -> Farmer 1 & Farmer 2 receive, landlord does not */
    for (i = 0; i < DDZ_NUM_SEATS; ++i) reset_spy_events(&sp[i]);
    check(ddz_client_send_msg(sp[1].cli, p3->id, DDZ_MSG_SCOPE_FARMERS) == 0,
          "farmer 1 sends FARMERS");
    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 1500) {
        for (i = 0; i < DDZ_NUM_SEATS; ++i) poll_msg_spy(&sp[i]);
        if (sp[1].msg_count >= 1 && sp[2].msg_count >= 1) break;
        Sleep(5);
    }
    /* Ping barrier on landlord client to flush any in-flight TCP lines */
    ddz_client_ping(sp[0].cli);
    Sleep(80);
    poll_msg_spy(&sp[0]);
    check(sp[1].msg_count == 1 && sp[2].msg_count == 1,
          "both farmers receive FARMERS message");
    check(sp[0].msg_count == 0,
          "landlord DdzClient receives ZERO FARMERS messages");
    check(sp[1].msg_seat[0] == 1 && sp[1].msg_id[0] == p3->id &&
          sp[1].msg_scope[0] == DDZ_MSG_SCOPE_FARMERS &&
          strcmp(sp[1].msg_text[0], p3->text) == 0,
          "farmer 1 receives exact FARMERS message & text");
    check(sp[2].msg_seat[0] == 1 && sp[2].msg_id[0] == p3->id &&
          sp[2].msg_scope[0] == DDZ_MSG_SCOPE_FARMERS &&
          strcmp(sp[2].msg_text[0], p3->text) == 0,
          "farmer 2 receives exact FARMERS message & text");

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        ddz_client_free(sp[i].cli);
        sp[i].cli = NULL;
    }
    Sleep(50);

    /* Part B: Verify at raw wire level that landlord socket never receives FARMERS line */
    memset(sp, 0, sizeof(sp));
    sp[0].my_seat = -1;
    sp[1].my_seat = -1;
    sp[2].my_seat = -1;

    ll_raw = net_connect("127.0.0.1", TEST_MSG_PORT_2);
    check(ll_raw != NULL, "raw landlord connects to seat 0");
    if (ll_raw) {
        net_send_line(ll_raw, "JOIN RawLandlord");
        Sleep(30);
    }
    sp[1].cli = ddz_client_new();
    ddz_client_connect(sp[1].cli, "127.0.0.1", TEST_MSG_PORT_2, "FarmerA");
    wait_one_connected(&sp[1], 3000);
    sp[2].cli = ddz_client_new();
    ddz_client_connect(sp[2].cli, "127.0.0.1", TEST_MSG_PORT_2, "FarmerB");
    wait_one_connected(&sp[2], 3000);
    check(sp[1].connected && sp[2].connected, "both farmer clients joined");

    if (ll_raw) net_send_line(ll_raw, "READY");
    ddz_client_ready(sp[1].cli);
    ddz_client_ready(sp[2].cli);

    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 3000) {
        poll_msg_spy(&sp[1]);
        poll_msg_spy(&sp[2]);
        if (sp[1].phase == DDZ_PHASE_BIDDING && sp[2].phase == DDZ_PHASE_BIDDING) break;
        Sleep(5);
    }
    check(sp[1].phase == DDZ_PHASE_BIDDING, "raw landlord round started");

    if (ll_raw) net_send_line(ll_raw, "BID 3");
    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 3000) {
        poll_msg_spy(&sp[1]);
        poll_msg_spy(&sp[2]);
        if (sp[1].phase == DDZ_PHASE_PLAYING && sp[1].landlord == 0) break;
        Sleep(5);
    }
    check(sp[1].phase == DDZ_PHASE_PLAYING && sp[1].landlord == 0,
          "raw landlord seat 0 became landlord");

    /* Drain initial start/deal lines on ll_raw */
    if (ll_raw) {
        pump_until_pong(ll_raw, lines, &n_lines, 64, 1500);
    }

    /* Reset spies, then exercise:
       - Landlord sends GLOBAL -> wire line MSG 0 <id> GLOBAL
       - Landlord sends FARMERS -> ERR 2007 FORBIDDEN_SCOPE
       - Farmer 1 sends FARMERS -> wire line MUST NOT appear on ll_raw!
       - Farmer 2 sends FARMERS -> wire line MUST NOT appear on ll_raw!
       - Farmer 1 sends GLOBAL -> wire line MSG 1 <id> GLOBAL appears on ll_raw!
       - Invalid id 99999 -> ERR 2006 BAD_MSG_ID */
    reset_spy_events(&sp[1]);
    reset_spy_events(&sp[2]);

    if (ll_raw) {
        char cmd[64];
        snprintf(cmd, sizeof(cmd), "MSG %d GLOBAL", p1->id);
        net_send_line(ll_raw, cmd);
        snprintf(cmd, sizeof(cmd), "MSG %d FARMERS", p2->id);
        net_send_line(ll_raw, cmd);
        net_send_line(ll_raw, "MSG 99999 GLOBAL");
    }
    ddz_client_send_msg(sp[1].cli, p3->id, DDZ_MSG_SCOPE_FARMERS);
    ddz_client_send_msg(sp[2].cli, p2->id, DDZ_MSG_SCOPE_FARMERS);
    ddz_client_send_msg(sp[1].cli, p1->id, DDZ_MSG_SCOPE_GLOBAL);

    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 2000) {
        poll_msg_spy(&sp[1]);
        poll_msg_spy(&sp[2]);
        if (sp[1].msg_count >= 4 && sp[2].msg_count >= 4) break;
        Sleep(5);
    }

    if (ll_raw) {
        char expect_ll_g[64];
        char expect_f1_g[64];
        snprintf(expect_ll_g, sizeof(expect_ll_g), "MSG 0 %d GLOBAL", p1->id);
        snprintf(expect_f1_g, sizeof(expect_f1_g), "MSG 1 %d GLOBAL", p1->id);
        pump_until_pong(ll_raw, lines, &n_lines, 64, 1500);
        for (i = 0; i < n_lines; ++i) {
            if (strcmp(lines[i], expect_ll_g) == 0) got_ll_global = 1;
            else if (strcmp(lines[i], expect_f1_g) == 0) got_f1_global = 1;
            else if (strcmp(lines[i], "ERR 2007 FORBIDDEN_SCOPE") == 0) got_ll_2007 = 1;
            else if (strcmp(lines[i], "ERR 2006 BAD_MSG_ID") == 0) got_2006 = 1;
            if (strncmp(lines[i], "MSG ", 4) == 0 && strstr(lines[i], "FARMERS") != NULL) {
                ll_saw_farmers = 1;
            }
        }
        net_close(ll_raw);
    }

    check(got_ll_global == 1, "raw landlord receives own MSG 0 <id> GLOBAL wire line");
    check(got_f1_global == 1, "raw landlord receives farmer GLOBAL wire line");
    check(got_ll_2007 == 1, "raw landlord receives ERR 2007 FORBIDDEN_SCOPE for FARMERS");
    check(got_2006 == 1, "raw landlord receives ERR 2006 BAD_MSG_ID");
    check(ll_saw_farmers == 0, "raw landlord TCP socket NEVER receives any FARMERS wire line");
    check(sp[1].msg_count == 4 && sp[2].msg_count == 4,
          "both farmers receive all 4 permitted messages (2 GLOBAL + 2 FARMERS)");

    ddz_client_free(sp[1].cli);
    ddz_client_free(sp[2].cli);
    ddz_server_stop(srv);
    ddz_server_free(srv);
}

static void msg_remove_dir_recursive(const char* dir)
{
    char pat[512];
    WIN32_FIND_DATAA fd;
    HANDLE h;

    if (!dir || !dir[0]) return;
    snprintf(pat, sizeof(pat), "%s\\*", dir);
    h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            char sub[512];
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
            snprintf(sub, sizeof(sub), "%s\\%s", dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                msg_remove_dir_recursive(sub);
            } else {
                DeleteFileA(sub);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(dir);
}

static void test_instance_catalog(void)
{
    DdzMessageCatalog cat;
    int default_cnt = ddz_messages_count();
    const DdzPresetMessage* p0 = ddz_messages_at(0);
    int id = 0;
    const char* text = NULL;
    /* UTF-8 BOM + comments + CRLF + LF */
    const char* custom_txt =
        "\xEF\xBB\xBF"
        "# custom room messages\r\n"
        "\r\n"
        "101\t\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE7\x9F\xAD\xE8\xAF\xAD\xE4\xB8\x80\r\n"
        "  # indented comment\n"
        "102\t\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE7\x9F\xAD\xE8\xAF\xAD\xE4\xBA\x8C\n";
    const char* expect_101 = "\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE7\x9F\xAD\xE8\xAF\xAD\xE4\xB8\x80";
    const char* expect_102 = "\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE7\x9F\xAD\xE8\xAF\xAD\xE4\xBA\x8C";

    printf("[messages] DdzMessageCatalog default, BOM/CRLF/LF load & replacement semantics\n");

    ddz_msg_catalog_init_default(&cat);
    check(ddz_msg_catalog_count(&cat) == default_cnt,
          "catalog init_default matches compile-time preset count");
    check(ddz_msg_catalog_at(&cat, 0, &id, &text) == 1 &&
          p0 != NULL && id == p0->id && text != NULL && strcmp(text, p0->text) == 0,
          "catalog init_default entry 0 matches ddz_messages_at(0)");
    check(ddz_msg_catalog_at(&cat, -1, &id, &text) == 0 &&
          ddz_msg_catalog_at(&cat, default_cnt, &id, &text) == 0,
          "catalog at() rejects out-of-range indices");
    check(ddz_msg_catalog_is_valid_id(&cat, p0->id) == 1,
          "catalog init_default validates default id");

    /* Load custom UTF-8 BOM + CRLF/LF text -> completely replaces defaults */
    check(ddz_msg_catalog_load_text(&cat, custom_txt, (int)strlen(custom_txt)) == 0,
          "catalog load_text succeeds on UTF-8 BOM + CRLF/LF + comments");
    check(ddz_msg_catalog_count(&cat) == 2, "custom catalog has exactly 2 entries");
    check(ddz_msg_catalog_is_valid_id(&cat, 101) == 1 &&
          ddz_msg_catalog_is_valid_id(&cat, 102) == 1,
          "custom catalog recognizes new IDs 101 and 102");
    check(ddz_msg_catalog_is_valid_id(&cat, p0->id) == 0,
          "replacement semantics: removed default ID is no longer valid in custom catalog");
    check(ddz_msg_catalog_text(&cat, 101) != NULL &&
          strcmp(ddz_msg_catalog_text(&cat, 101), expect_101) == 0,
          "custom catalog resolves ID 101 UTF-8 text");
    check(ddz_msg_catalog_text(&cat, 102) != NULL &&
          strcmp(ddz_msg_catalog_text(&cat, 102), expect_102) == 0,
          "custom catalog resolves ID 102 UTF-8 text");
    check(ddz_msg_catalog_text(&cat, p0->id) == NULL,
          "custom catalog returns NULL for removed default ID");

    /* Invalid inputs fail atomically without modifying existing catalog */
    check(ddz_msg_catalog_load_text(&cat, "", 0) == -1, "empty text rejected");
    check(ddz_msg_catalog_load_text(&cat, "# only comments\n\n", 17) == -1,
          "comments-only text rejected");
    check(ddz_msg_catalog_load_text(&cat, "101 no_tab_here\n", 16) == -1,
          "missing tab separator rejected");
    check(ddz_msg_catalog_load_text(&cat, "abc\tBadId\n", 10) == -1,
          "non-numeric ID rejected");
    check(ddz_msg_catalog_load_text(&cat, "0\tZeroId\n", 9) == -1,
          "non-positive ID rejected");
    check(ddz_msg_catalog_load_text(&cat, "101\tA\n101\tDup\n", 14) == -1,
          "duplicate ID rejected");
    check(ddz_msg_catalog_count(&cat) == 2 &&
          ddz_msg_catalog_is_valid_id(&cat, 101) == 1 &&
          ddz_msg_catalog_is_valid_id(&cat, 102) == 1,
          "failed load_text leaves existing catalog completely unchanged");

    /* Global compile-time preset table remains untouched */
    check(ddz_messages_count() == default_cnt &&
          ddz_messages_is_valid_id(p0->id) == 1 &&
          ddz_messages_is_valid_id(101) == 0,
          "global ddz_messages_* remains untouched after custom catalog load");
}

static void test_custom_messages_isolation(void)
{
    char res_dir[256];
    char msg_path[320];
    char cache_dir[256];
    const char* file_content =
        "\xEF\xBB\xBF"
        "# room custom messages\r\n"
        "101\t\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE6\xB6\x88\xE6\x81\xAF\xE4\xB8\x80\r\n"
        "102\t\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE6\xB6\x88\xE6\x81\xAF\xE4\xBA\x8C\n";
    const char* expect_101 = "\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE6\xB6\x88\xE6\x81\xAF\xE4\xB8\x80";
    const char* expect_102 = "\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89\xE6\xB6\x88\xE6\x81\xAF\xE4\xBA\x8C";
    int default_cnt = ddz_messages_count();
    const DdzPresetMessage* p0 = ddz_messages_at(0);
    FILE* fp;
    DdzServerConfig cfg;
    DdzServer* srv = NULL;
    MsgSpy sp[DDZ_NUM_SEATS];
    int i;
    DWORD t0;
    char text_buf[DDZ_MSG_TEXT_CAP];
    int got_id = 0;

    printf("[messages] end-to-end custom messages.txt server/client isolation\n");

    CreateDirectoryA("build", NULL);
    snprintf(res_dir, sizeof(res_dir), "build\\test_msg_res_%lu",
             (unsigned long)GetCurrentProcessId());
    snprintf(cache_dir, sizeof(cache_dir), "build\\test_msg_cache_%lu",
             (unsigned long)GetCurrentProcessId());
    msg_remove_dir_recursive(res_dir);
    msg_remove_dir_recursive(cache_dir);
    check(CreateDirectoryA(res_dir, NULL) != 0, "create temp res_dir for messages.txt");

    snprintf(msg_path, sizeof(msg_path), "%s\\messages.txt", res_dir);
    fp = fopen(msg_path, "wb");
    check(fp != NULL, "create temp messages.txt");
    if (fp) {
        fwrite(file_content, 1, strlen(file_content), fp);
        fclose(fp);
    }

    memset(&cfg, 0, sizeof(cfg));
    cfg.port = TEST_MSG_PORT_3;
    cfg.bot_seats = 0;
    cfg.first_bidder = 0;
    cfg.seed = 9090u;
    cfg.bid_timeout_ms = -1;
    cfg.play_timeout_ms = -1;
    cfg.res_policy = DDZ_RES_POLICY_REQUIRED;
    snprintf(cfg.res_dir, sizeof(cfg.res_dir), "%s", res_dir);

    srv = ddz_server_new(&cfg);
    check(srv != NULL, "custom messages server created");
    if (!srv) {
        msg_remove_dir_recursive(res_dir);
        msg_remove_dir_recursive(cache_dir);
        return;
    }
    check(ddz_server_start_async(srv) == 0, "custom messages server started");
    Sleep(30);

    memset(sp, 0, sizeof(sp));
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        char nick[32];
        snprintf(nick, sizeof(nick), "CustomP%d", i);
        sp[i].cli = ddz_client_new();
        sp[i].my_seat = -1;
        sp[i].landlord = -1;
        sp[i].turn = -1;
        check(ddz_client_set_cache_dir(sp[i].cli, cache_dir) == 0,
              "client sets isolated temp cache dir");
        check(ddz_client_connect(sp[i].cli, "127.0.0.1", TEST_MSG_PORT_3, nick) == 0,
              "client starts connect to custom messages server");
        check(wait_one_connected(&sp[i], 5000) == 1,
              "client downloaded messages.txt and joined in seat order");
    }

    check(wait_cond_3(sp, all_connected, 5000) == 1,
          "all 3 clients downloaded messages.txt and joined");

    /* Verify client-local catalog has custom entries while global defaults remain untouched */
    check(ddz_client_msg_count(sp[0].cli) == 2, "client loaded 2 custom messages");
    text_buf[0] = '\0';
    check(ddz_client_msg_at(sp[0].cli, 0, &got_id, text_buf, (int)sizeof(text_buf)) == 1 &&
          got_id == 101 && strcmp(text_buf, expect_101) == 0,
          "ddz_client_msg_at(0) returns custom ID 101 and UTF-8 text");
    text_buf[0] = '\0';
    check(ddz_client_msg_text(sp[0].cli, 102, text_buf, (int)sizeof(text_buf)) > 0 &&
          strcmp(text_buf, expect_102) == 0,
          "ddz_client_msg_text(102) returns custom UTF-8 text");
    check(ddz_client_msg_text(sp[0].cli, p0->id, text_buf, (int)sizeof(text_buf)) == 0,
          "ddz_client_msg_text returns 0 for removed default ID");
    check(ddz_messages_count() == default_cnt &&
          ddz_messages_is_valid_id(p0->id) == 1 &&
          ddz_messages_is_valid_id(101) == 0,
          "global ddz_messages_* unaffected by client room custom catalog");

    /* Enter BIDDING to exercise server authoritative validation of custom vs removed IDs */
    for (i = 0; i < DDZ_NUM_SEATS; ++i) ddz_client_ready(sp[i].cli);
    check(wait_cond_3(sp, all_bidding, 3000) == 1, "all 3 clients entered BIDDING");

    /* Sending removed default ID must be rejected with ERR 2006 BAD_MSG_ID */
    for (i = 0; i < DDZ_NUM_SEATS; ++i) reset_spy_events(&sp[i]);
    check(ddz_client_send_msg(sp[0].cli, p0->id, DDZ_MSG_SCOPE_GLOBAL) == 0,
          "send removed default msg_id to custom room");
    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 1500) {
        for (i = 0; i < DDZ_NUM_SEATS; ++i) poll_msg_spy(&sp[i]);
        if (sp[0].err_count >= 1) break;
        Sleep(5);
    }
    check(sp[0].err_count == 1 && sp[0].last_err == DDZ_ERR_BAD_MSG_ID,
          "server with custom messages.txt rejects removed default ID with ERR 2006");
    check(sp[0].msg_count == 0 && sp[1].msg_count == 0 && sp[2].msg_count == 0,
          "rejected default ID broadcasts nothing");

    /* Sending custom ID 101 must succeed and deliver custom text to all 3 clients */
    for (i = 0; i < DDZ_NUM_SEATS; ++i) reset_spy_events(&sp[i]);
    check(ddz_client_send_msg(sp[1].cli, 101, DDZ_MSG_SCOPE_GLOBAL) == 0,
          "send custom msg_id 101");
    t0 = GetTickCount();
    while ((int)(GetTickCount() - t0) < 1500) {
        for (i = 0; i < DDZ_NUM_SEATS; ++i) poll_msg_spy(&sp[i]);
        if (sp[0].msg_count >= 1 && sp[1].msg_count >= 1 && sp[2].msg_count >= 1) break;
        Sleep(5);
    }
    check(sp[0].msg_count == 1 && sp[1].msg_count == 1 && sp[2].msg_count == 1,
          "all 3 clients receive custom msg_id 101");
    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        check(sp[i].msg_seat[0] == 1 && sp[i].msg_id[0] == 101 &&
              sp[i].msg_scope[0] == DDZ_MSG_SCOPE_GLOBAL &&
              strcmp(sp[i].msg_text[0], expect_101) == 0,
              "client DDZ_EV_MSG carries custom ID 101 and custom UTF-8 text");
    }

    for (i = 0; i < DDZ_NUM_SEATS; ++i) {
        ddz_client_free(sp[i].cli);
        sp[i].cli = NULL;
    }
    ddz_server_stop(srv);
    ddz_server_free(srv);

    msg_remove_dir_recursive(res_dir);
    msg_remove_dir_recursive(cache_dir);
}

int main(void)
{
    if (net_init() != 0) {
        printf("net_init failed\n");
        return 1;
    }

    test_preset_catalog();
    test_instance_catalog();
    test_raw_validation();
    test_role_filtering_and_bidding();
    test_custom_messages_isolation();

    net_shutdown();
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
