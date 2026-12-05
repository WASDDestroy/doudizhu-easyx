/* ============================================================================
 *  ddz_server —— 斗地主服务端入口（控制台程序，不链接 EasyX）
 *
 *  构建：build.bat server     产物：build\ddz_server.exe
 *  规范：docs/01-协议规范.md
 * ========================================================================== */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ddz_protocol.h"
#include "ddz_server.h"
#include "res_store.h"

static void print_usage(void)
{
    printf(
        "usage: ddz_server [options]\n"
        "  --port <n>            监听端口（默认 %d）\n"
        "  --bots <mask>         bot 席位掩码 0..7（bit0/1/2 对应座位 0/1/2，默认 0）\n"
        "  --first <seat>        固定首个叫分座位 0..2（默认随机）\n"
        "  --seed <n>            洗牌种子，0 表示用时间（默认 0，固定可复现对局）\n"
        "  --bid-timeout <s>     叫分超时秒数（0=默认 %d，-1=禁用，1..3600）\n"
        "  --play-timeout <s>    出牌超时秒数（0=默认 %d，-1=禁用，1..3600）\n"
        "  --res-dir <path>      服务端主题资源目录（可重复多次，按出现顺序高→低优先级，最多 %d 个）\n"
        "  --res-policy <mode>   资源下载策略：none|optional|required（默认 none）\n"
        "  --verbose             打印每条收发\n"
        "  -h, --help            显示本帮助\n",
        DDZ_DEFAULT_PORT, DDZ_BID_TIMEOUT_SEC, DDZ_PLAY_TIMEOUT_SEC, DDZ_RES_MAX_PACKS);
}

int main(int argc, char** argv)
{
    DdzServerConfig cfg;
    DdzServer*      s;
    int             i;

    memset(&cfg, 0, sizeof(cfg));
    cfg.port = DDZ_DEFAULT_PORT;
    cfg.first_bidder = -1;
    cfg.res_policy = DDZ_RES_POLICY_NONE;

    for (i = 1; i < argc; ++i) {
        const char* a = argv[i];

        if (strcmp(a, "--port") == 0 && i + 1 < argc) {
            cfg.port = atoi(argv[++i]);
        } else if (strcmp(a, "--bots") == 0 && i + 1 < argc) {
            cfg.bot_seats = atoi(argv[++i]);
        } else if (strcmp(a, "--first") == 0 && i + 1 < argc) {
            cfg.first_bidder = atoi(argv[++i]);
        } else if (strcmp(a, "--seed") == 0 && i + 1 < argc) {
            cfg.seed = (unsigned)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(a, "--bid-timeout") == 0 && i + 1 < argc) {
            int sec = atoi(argv[++i]);
            if (sec > 3600) { printf("bad bid timeout: %d\n", sec); return 2; }
            cfg.bid_timeout_ms = (sec < 0) ? -1 : ((sec == 0) ? 0 : sec * 1000);
        } else if (strcmp(a, "--play-timeout") == 0 && i + 1 < argc) {
            int sec = atoi(argv[++i]);
            if (sec > 3600) { printf("bad play timeout: %d\n", sec); return 2; }
            cfg.play_timeout_ms = (sec < 0) ? -1 : ((sec == 0) ? 0 : sec * 1000);
        } else if (strcmp(a, "--res-dir") == 0 && i + 1 < argc) {
            const char* dir = argv[++i];
            if (strlen(dir) >= sizeof(cfg.res_dir)) {
                printf("res dir path too long\n");
                return 2;
            }
            if (cfg.res_dir_count >= DDZ_RES_MAX_PACKS) {
                printf("too many --res-dir packs (max %d)\n", DDZ_RES_MAX_PACKS);
                return 2;
            }
            snprintf(cfg.res_dirs[cfg.res_dir_count], sizeof(cfg.res_dirs[0]), "%s", dir);
            if (cfg.res_dir_count == 0) {
                snprintf(cfg.res_dir, sizeof(cfg.res_dir), "%s", dir);
            }
            cfg.res_dir_count++;
        } else if (strcmp(a, "--res-policy") == 0 && i + 1 < argc) {
            const char* pol = argv[++i];
            int parsed = DDZ_RES_POLICY_NONE;
            if (ddz_res_policy_from_str(pol, &parsed) != 0) {
                printf("bad res policy: %s (expected none|optional|required)\n", pol);
                return 2;
            }
            cfg.res_policy = parsed;
        } else if (strcmp(a, "--verbose") == 0) {
            cfg.verbose = 1;
        } else if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            print_usage();
            return 0;
        } else {
            printf("unknown option: %s\n\n", a);
            print_usage();
            return 2;
        }
    }

    if (cfg.port < 1 || cfg.port > 65535) { printf("bad port: %d\n", cfg.port); return 2; }
    if (cfg.bot_seats < 0 || cfg.bot_seats > 7) { printf("bad bots mask (0..7)\n"); return 2; }
    if (cfg.first_bidder < -1 || cfg.first_bidder > 2) { printf("bad first seat\n"); return 2; }

    s = ddz_server_new(&cfg);
    if (!s) {
        printf("start failed: %s\n", ddz_server_last_error());
        return 1;
    }

    {
        int rc = ddz_server_run(s);
        ddz_server_free(s);
        return rc;
    }
}
