#ifndef DDZ_TCP_H
#define DDZ_TCP_H
/* ============================================================================
 *  tcp.h —— winsock 的最小封装（内部使用，不属于对外接口）
 *
 *  只做字节搬运，不认识任何牌的概念。所有 socket 都是非阻塞的：
 *  没有数据时立即返回，不会卡住 UI 主循环或服务端事件循环。
 *
 *  net_recv_line 的返回值约定是整个网络层的基础：
 *     >0  读到一行（已去掉 \r\n，\0 结尾），值为长度
 *      0  暂时没有完整行（缓冲区里可能存着半行）
 *     -1  对端正常关闭
 *     -2  出错
 *     -3  行超长（超过调用方给的 cap，或内部缓冲塞满仍无换行）
 * ========================================================================== */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NetListener NetListener;
typedef struct NetConn NetConn;
typedef struct NetUdp NetUdp;

typedef struct {
    uint32_t ip;
    uint32_t mask;
    uint32_t bcast;
    int      is_loopback;
} NetLocalIface;

int         net_init(void);
void        net_shutdown(void);
const char* net_last_error(void);

/* 监听 0.0.0.0:port，失败返回 NULL */
NetListener* net_listen(int port);
void         net_listener_free(NetListener*);
intptr_t     net_listener_handle(NetListener*);
NetConn*     net_accept(NetListener*);        /* 非阻塞，无连接返回 NULL */

NetConn*     net_connect(const char* host, int port);
NetConn*     net_connect_begin(const char* ipv4, int port);
NetConn*     net_connect_begin_host(const char* host, int port,
                                    char* err_buf, int err_cap);
int          net_connect_check(NetConn* c);
int          net_connect_check_err(NetConn* c, int* wsa_err_out);
intptr_t     net_handle(NetConn*);

int          net_recv_line(NetConn* c, char* buf, int cap);
int          net_send_line(NetConn* c, const char* s);      /* 追加 '\n' */
int          net_send_pending(NetConn* c);                  /* 0=发完 >0=剩 <0=错 */
int          net_out_pending_bytes(NetConn* c);             /* 待发送字节数（0=空/失效） */
int          net_has_pending(NetConn* c);
int          net_has_input(NetConn* c);
void         net_close(NetConn* c);

/* 非阻塞 UDP 封装（只搬运数据报） */
NetUdp*      net_udp_open(int port, int enable_broadcast);
void         net_udp_close(NetUdp* u);
intptr_t     net_udp_handle(NetUdp* u);
int          net_udp_send(NetUdp* u, const char* ipv4, int port,
                          const char* data, int len);
int          net_udp_recv(NetUdp* u, char* buf, int cap,
                          char* ip_out, int ip_cap, int* port_out);

/* 取本机第一个非回环 IPv4，用于启动时打印"队友该连哪个地址" */
int          net_local_ip(char* buf, int cap);
int          net_local_ifaces(NetLocalIface* out, int cap);

#ifdef __cplusplus
}
#endif
#endif /* DDZ_TCP_H */
