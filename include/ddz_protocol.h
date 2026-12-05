#ifndef DDZ_PROTOCOL_H
#define DDZ_PROTOCOL_H
/* ============================================================================
 *  斗地主服务端 —— 三方共享的协议常量（服务端 / GUI 客户端 / bot 共用同一份）
 *
 *  本文件是纯常量与纯函数宏，不含任何状态、不依赖任何库。
 *  可以被 .c 和 .cpp 同时 #include。
 *
 *  规范来源：docs/01-协议规范.md
 *  改动本文件前先改文档。
 * ========================================================================== */

#define DDZ_PROTOCOL_VERSION   2
#define DDZ_DEFAULT_PORT       9527

#define DDZ_NUM_SEATS          3       /* 固定 3 人一桌 */
#define DDZ_MAX_HAND           20      /* 地主最多 17+3 张 */
#define DDZ_LINE_MAX           512     /* 控制行协议上限（不含 \n） */
#define DDZ_RES_LINE_MAX       4096    /* 资源数据分片行上限（不含 \n） */
#define DDZ_RES_CHUNK_B64_LEN  3600    /* 单片资源 BASE64 上限（整行 <= DDZ_RES_LINE_MAX） */
#define DDZ_NICK_LEN           32
#define DDZ_USER_ID_LEN        32
#define DDZ_TEXT_LEN           64

#define DDZ_BID_TIMEOUT_SEC    20      /* 叫分倒计时默认秒数 */
#define DDZ_PLAY_TIMEOUT_SEC   30      /* 出牌倒计时默认秒数 */

/* ----------------------------------------------------------- 资源下载与上限 */
#define DDZ_RES_KEY_LEN           64
#define DDZ_RES_TYPE_LEN          16
#define DDZ_RES_SHA256_HEX_LEN    64
#define DDZ_RES_MAX_ITEMS         128
#define DDZ_RES_MAX_FILE_BYTES    (16 * 1024 * 1024)
#define DDZ_RES_MAX_TOTAL_BYTES   (64 * 1024 * 1024)
#define DDZ_RES_MAX_RETRIES       3
#define DDZ_RES_STALL_TIMEOUT_MS  15000
#define DDZ_RES_PATH_MAX          512
#define DDZ_RES_MAX_PACKS         16

/* ------------------------------------------------------------- 头像 */
#define DDZ_AVATAR_SIZE           256
#define DDZ_AVATAR_BMP_BYTES      196662  /* 54 + 256 * 256 * 3 */
#define DDZ_AVATAR_MAX_RAW_BYTES  262208  /* covers 24/32-bit 256x256 BMP */
#define DDZ_AVATAR_MAX_B64_LEN    349616  /* ceil(DDZ_AVATAR_MAX_RAW_BYTES / 3) * 4 */
#define DDZ_AVATAR_NONE_MAGIC     "DDZ_DEFAULT_AVATAR"
#define DDZ_AVATAR_NONE_MAGIC_LEN 18

/* ---------------------------------------------------------------- 牌 */
#define DDZ_NUM_CARDS          54
#define DDZ_CARD_JOKER_SMALL   52
#define DDZ_CARD_JOKER_BIG     53

/* 牌 id = suit * 13 + rank；52=小王，53=大王
 * rank: 0=3 1=4 2=5 3=6 4=7 5=8 6=9 7=10 8=J 9=Q 10=K 11=A 12=2
 * 大小顺序：rank 0..12，然后 13(小王) < 14(大王) */
static inline int ddz_card_rank(int id)
{
    return (id < DDZ_CARD_JOKER_SMALL) ? (id % 13) : (id - 52 + 13);
}

static inline int ddz_card_suit(int id)
{
    return (id < DDZ_CARD_JOKER_SMALL) ? (id / 13) : 4;   /* 4 = 王 */
}

static inline int ddz_card_is_joker(int id)
{
    return id >= DDZ_CARD_JOKER_SMALL;
}

/* -------------------------------------------------------------- 牌型 */
typedef enum {
    DDZ_COMBO_NONE       = 0,
    DDZ_COMBO_SINGLE     = 1,
    DDZ_COMBO_PAIR       = 2,
    DDZ_COMBO_TRIPLE     = 3,
    DDZ_COMBO_TRIPLE_ONE = 4,
    DDZ_COMBO_TRIPLE_TWO = 5,
    DDZ_COMBO_STRAIGHT   = 6,
    DDZ_COMBO_BOMB       = 7,
    DDZ_COMBO_ROCKET     = 8,

    /* v1.1 新增牌型。数值只能往后追加，不能改已有值（协议/回放兼容）。 */
    DDZ_COMBO_PAIR_STRAIGHT   = 9,   /* 连对：连续对子，如 334455 */
    DDZ_COMBO_AIRPLANE        = 10,  /* 飞机：连续三张，如 333444 */
    DDZ_COMBO_AIRPLANE_ONE    = 11,  /* 飞机带单：333444 + 2 张单牌 */
    DDZ_COMBO_AIRPLANE_TWO    = 12,  /* 飞机带对：333444 + 2 对 */

    /* v1.2 新增牌型。同样只能往后追加。 */
    DDZ_COMBO_FOUR_TWO        = 13   /* 四带二：3333 + 2 张任意单牌 */
} DdzComboType;

/* -------------------------------------------------------------- 阶段 */
typedef enum {
    DDZ_PHASE_WAITING = 0,
    DDZ_PHASE_BIDDING = 1,
    DDZ_PHASE_PLAYING = 2,
    DDZ_PHASE_OVER    = 3
} DdzPhase;

/* -------------------------------------------------------------- 阵营 */
#define DDZ_SIDE_FARMER     0
#define DDZ_SIDE_LANDLORD   1

/* ------------------------------------------------------------ 快捷短消息 */
typedef enum {
    DDZ_MSG_SCOPE_GLOBAL  = 0,
    DDZ_MSG_SCOPE_FARMERS = 1
} DdzMsgScope;

/* ------------------------------------------------------------ 资源下载枚举 */
typedef enum {
    DDZ_RES_POLICY_NONE     = 0,
    DDZ_RES_POLICY_OPTIONAL = 1,
    DDZ_RES_POLICY_REQUIRED = 2
} DdzResPolicy;

typedef enum {
    DDZ_RES_SCOPE_THEME   = 0,
    DDZ_RES_SCOPE_DYNAMIC = 1
} DdzResScope;

typedef enum {
    DDZ_RES_ACK_OK      = 0,
    DDZ_RES_ACK_PARTIAL = 1,
    DDZ_RES_ACK_SKIP    = 2
} DdzResAckStatus;

/* ------------------------------------------------------------ 错误码 */
#define DDZ_OK                    0

#define DDZ_ERR_LINE_TOO_LONG     1001
#define DDZ_ERR_BAD_COMMAND       1002
#define DDZ_ERR_NOT_JOINED        1003
#define DDZ_ERR_NOT_YOUR_TURN     1004
#define DDZ_ERR_BAD_PHASE         1005
#define DDZ_ERR_ROOM_FULL         1010
#define DDZ_ERR_BAD_SEAT          1011
#define DDZ_ERR_ALREADY_JOINED    1012
#define DDZ_ERR_RES_REQUIRED      1013
#define DDZ_ERR_RES_NOT_FOUND     1014
#define DDZ_ERR_RES_INVALID       1015
#define DDZ_ERR_RES_TOO_LARGE     1016
#define DDZ_ERR_BAD_COMBO         2001
#define DDZ_ERR_CARD_NOT_OWNED    2002
#define DDZ_ERR_CANNOT_BEAT       2003
#define DDZ_ERR_MUST_BEAT         2004
#define DDZ_ERR_BAD_BID           2005
#define DDZ_ERR_BAD_MSG_ID        2006
#define DDZ_ERR_FORBIDDEN_SCOPE   2007
#define DDZ_ERR_INTERNAL          9001

#endif /* DDZ_PROTOCOL_H */
