/* ============================================================================
 *  ddz_server —— 斗地主服务端入口（控制台程序，不链接 EasyX）
 *
 *  构建：build.bat server     产物：build\ddz_server.exe
 *  规范：docs/01-协议规范.md
 * ========================================================================== */
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ddz_protocol.h"
#include "ddz_server.h"

static void print_usage(void)
{
    std::printf(
        "usage: ddz_server [options]\n"
        "  --port <n>      监听端口（默认 %d）\n"
        "  --bots <mask>   bot 席位掩码 0..7（bit0/1/2 对应座位 0/1/2，默认 0）\n"
        "  --first <seat>  固定首个叫分座位 0..2（默认随机）\n"
        "  --seed <n>      洗牌种子，0 表示用时间（默认 0，固定可复现对局）\n"
        "  --verbose       打印每条收发\n"
        "  -h, --help      显示本帮助\n",
        DDZ_DEFAULT_PORT);
}

int main(int argc, char** argv)
{
    DdzServerConfig cfg;
    DdzServer*      s;

    std::memset(&cfg, 0, sizeof(cfg));
    cfg.port = DDZ_DEFAULT_PORT;
    cfg.first_bidder = -1;

    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];

        if (std::strcmp(a, "--port") == 0 && i + 1 < argc) {
            cfg.port = std::atoi(argv[++i]);
        } else if (std::strcmp(a, "--bots") == 0 && i + 1 < argc) {
            cfg.bot_seats = std::atoi(argv[++i]);
        } else if (std::strcmp(a, "--first") == 0 && i + 1 < argc) {
            cfg.first_bidder = std::atoi(argv[++i]);
        } else if (std::strcmp(a, "--seed") == 0 && i + 1 < argc) {
            cfg.seed = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 10));
        } else if (std::strcmp(a, "--verbose") == 0) {
            cfg.verbose = 1;
        } else if (std::strcmp(a, "-h") == 0 || std::strcmp(a, "--help") == 0) {
            print_usage();
            return 0;
        } else {
            std::printf("unknown option: %s\n\n", a);
            print_usage();
            return 2;
        }
    }

    if (cfg.port < 1 || cfg.port > 65535) { std::printf("bad port: %d\n", cfg.port); return 2; }
    if (cfg.bot_seats < 0 || cfg.bot_seats > 7) { std::printf("bad bots mask (0..7)\n"); return 2; }
    if (cfg.first_bidder < -1 || cfg.first_bidder > 2) { std::printf("bad first seat\n"); return 2; }

    s = ddz_server_new(&cfg);
    if (!s) {
        std::printf("start failed: %s\n", ddz_server_last_error());
        return 1;
    }

    {
        int rc = ddz_server_run(s);
        ddz_server_free(s);
        return rc;
    }
}
