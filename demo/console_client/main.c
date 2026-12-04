/* ============================================================================
 *  console client —— 无 GUI 的验证客户端（同时也是"怎么用 ddz_client"的范本）
 *
 *  这个文件是**纯 C**（用 gcc -std=c99 编译），用来说明接口对只有 C 基础的
 *  队友是友好的：没有 class、没有 template、没有 lambda。
 *
 *  行为：连上服务器 → 自动 READY → 叫分/出牌交给 ddz_bot_decide
 *  用法：ddz_console.exe [--host 127.0.0.1] [--port 9527] [--nick alice] [--rounds 1]
 * ========================================================================== */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "ddz_client.h"
#include "ddz_rules.h"
#include "ddz_bot.h"
#include "messages.h"

static DdzClient* g_cli;

static void show_hand(void)
{
    int hand[DDZ_MAX_HAND];
    int n = ddz_client_hand(g_cli, hand, DDZ_MAX_HAND);
    int i;

    printf("   my hand (%2d):", n);
    for (i = 0; i < n; ++i) printf(" %d", hand[i]);
    printf("\n");
}

static void say_bid(int seat, int score)
{
    if (seat == ddz_client_my_seat(g_cli)) {
        printf(" -> I bid %d\n", score);
    } else {
        printf(" -> seat %d bid %d\n", seat, score);
    }
}

/* 该我做决定时，用 bot 逻辑算一手 */
static void do_bid(int top)
{
    DdzBotView v;
    int score;

    memset(&v, 0, sizeof(v));
    v.seat = ddz_client_my_seat(g_cli);
    v.hand_n = ddz_client_hand(g_cli, v.hand, DDZ_MAX_HAND);
    v.landlord = ddz_client_landlord(g_cli);

    score = ddz_bot_bid(&v, top, 0);
    ddz_client_bid(g_cli, score);
    printf(" -> I bid %d (top was %d)\n", score, top);
}

static void do_play(const DdzEvent* e)
{
    DdzBotView v;
    int cards[DDZ_MAX_HAND];
    int n;

    memset(&v, 0, sizeof(v));
    v.seat = ddz_client_my_seat(g_cli);
    v.hand_n = ddz_client_hand(g_cli, v.hand, DDZ_MAX_HAND);
    v.landlord = ddz_client_landlord(g_cli);
    v.lead = e->lead;

    if (!e->lead) {
        v.last.type = e->last_type;
        v.last.main = e->last_main;
        v.last.len  = e->last_len;
    }

    n = ddz_bot_decide(&v, cards, DDZ_MAX_HAND);
    if (n > 0) {
        ddz_client_play(g_cli, cards, n);
        printf(" -> I play (%d cards)\n", n);
    } else {
        ddz_client_pass(g_cli);
        printf(" -> I pass\n");
    }
}

static void handle(const DdzEvent* e, int* rounds_done, int want_rounds)
{
    switch (e->type) {
    case DDZ_EV_CONNECTED:
        printf("[me] seat %d\n", e->seat);
        ddz_client_ready(g_cli);
        break;

    case DDZ_EV_SEAT:
        printf("[seat %d] %s joined\n", e->seat, e->text);
        break;

    case DDZ_EV_SEAT_LEAVE:
        printf("[seat %d] left\n", e->seat);
        break;

    case DDZ_EV_START:
        printf("[round] start, first bidder = %d\n", e->value);
        break;

    case DDZ_EV_HAND:
        if (e->ncards == 17) show_hand();
        break;

    case DDZ_EV_LANDLORD:
        printf("[landlord] seat %d, bottom = %d %d %d, base = %d\n",
               e->seat, e->cards[0], e->cards[1], e->cards[2], e->value);
        show_hand();
        break;

    case DDZ_EV_BID_TURN:
        if (e->seat == ddz_client_my_seat(g_cli)) do_bid(e->value);
        break;

    case DDZ_EV_BID_DONE:
        say_bid(e->seat, e->value);
        break;

    case DDZ_EV_TURN:
        if (e->seat == ddz_client_my_seat(g_cli)) do_play(e);
        break;

    case DDZ_EV_PLAYED:
        printf("[play] seat %d type=%d cards=%d\n", e->seat, e->value, e->ncards);
        break;

    case DDZ_EV_PASSED:
        printf("[pass] seat %d\n", e->seat);
        break;

    case DDZ_EV_MULT:
        printf("[mult] x%d\n", e->value);
        break;

    case DDZ_EV_ERROR:
        printf("[error] code=%d %s\n", e->value, e->text);
        break;

    case DDZ_EV_OVER:
        ++(*rounds_done);
        printf("[over] side=%d (0=farmer 1=landlord) winner_seat=%d  round %d/%d\n",
               e->value, e->seat, *rounds_done, want_rounds);
        if (*rounds_done < want_rounds) {
            Sleep(100);
            ddz_client_ready(g_cli);
        }
        break;

    case DDZ_EV_DISCONNECTED:
        printf("[disconnected]\n");
        break;

    case DDZ_EV_REMATCH_REQ:
        printf("[rematch] seat %d (%s) requested rematch\n", e->seat, e->text);
        break;

    case DDZ_EV_AVATAR:
        printf("[avatar] seat %d (%s)\n", e->seat, e->value ? "256x256 bitmap" : "default magic fallback");
        break;

    case DDZ_EV_MSG: {
        const char* txt = ddz_messages_text(e->value);
        printf("[msg] seat %d (%s) #%d: %s\n",
               e->seat,
               (e->scope == DDZ_MSG_SCOPE_FARMERS) ? "FARMERS" : "GLOBAL",
               e->value,
               txt ? txt : "(unknown)");
        break;
    }

    default:
        break;
    }
}

int main(int argc, char** argv)
{
    const char* host = "127.0.0.1";
    const char* nick = "botclient";
    int port = DDZ_DEFAULT_PORT;
    int want_rounds = 1;
    int rounds_done = 0;
    int i;

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--host") && i + 1 < argc) host = argv[++i];
        else if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--nick") && i + 1 < argc) nick = argv[++i];
        else if (!strcmp(argv[i], "--rounds") && i + 1 < argc) want_rounds = atoi(argv[++i]);
        else {
            printf("usage: ddz_console [--host H] [--port N] [--nick NAME] [--rounds N]\n");
            return 2;
        }
    }

    g_cli = ddz_client_new();
    if (!g_cli) { printf("client_new failed\n"); return 1; }

    printf("connecting to %s:%d as %s ...\n", host, port, nick);
    if (ddz_client_connect(g_cli, host, port, nick) != 0) {
        printf("connect failed: %s\n", ddz_client_last_error(g_cli));
        ddz_client_free(g_cli);
        return 1;
    }

    {
        DdzEvent ev[8];
        int spins = 0;

        while (rounds_done < want_rounds && spins < 100000) {
            int n = ddz_client_poll(g_cli, ev, 8);
            if (n < 0) break;
            for (i = 0; i < n; ++i) handle(&ev[i], &rounds_done, want_rounds);
            Sleep(10);
            ++spins;
        }
    }

    ddz_client_free(g_cli);
    return rounds_done >= want_rounds ? 0 : 1;
}
