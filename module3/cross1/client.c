#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "packet.h"
#include "rawsock.h"

#define REPLY_TIMEOUT_MS 2000
#define STDIN_POLL_MS    200    // чтобы регулярно проверять g_stop
#define CLOSE_REPEATS    3      // UDP ненадёжен, сервер к повторам безразличен

static volatile sig_atomic_t g_stop = 0;

typedef struct {
    int fd;
    uint32_t server_ip;   // host order
    uint16_t local_port;
} client_ctx_t;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static int parse_port(const char *s, uint16_t *out)
{
    char *end;
    unsigned long v = strtoul(s, &end, 10);
    if (*s == '\0' || *end != '\0' || v < 1 || v > 65535)
        return -1;
    *out = (uint16_t)v;
    return 0;
}

static int send_line(const client_ctx_t *c, const char *line, size_t len)
{
    uint8_t payload[PROTO_MAX_MSG + 1];
    size_t n = proto_encode_data(payload, sizeof payload, line, len);

    if (n == 0)
        return -1;
    return rawsock_send_udp(c->fd, c->server_ip, c->local_port, SERVER_PORT,
                            payload, n);
}

// длина ответа, 0 = таймаут или прерывание сигналом, -1 = ошибка
static int wait_reply(const client_ctx_t *c, char *out, size_t cap)
{
    uint8_t buf[2048];
    udp_packet_view_t pkt;
    size_t n;
    int r = rawsock_recv_udp(c->fd, c->local_port, SERVER_PORT,
                             REPLY_TIMEOUT_MS, buf, sizeof buf, &pkt);

    if (r <= 0)
        return r;

    n = pkt.payload_len < cap ? pkt.payload_len : cap;
    memcpy(out, pkt.payload, n);
    return (int)n;
}

static void send_close(const client_ctx_t *c)
{
    uint8_t payload[1];
    size_t n = proto_encode_close(payload, sizeof payload);

    for (int i = 0; i < CLOSE_REPEATS; i++)
        rawsock_send_udp(c->fd, c->server_ip, c->local_port, SERVER_PORT,
                         payload, n);
}

static void handle_line(const client_ctx_t *c, const char *line, size_t len)
{
    char reply[PROTO_MAX_MSG + 32];
    int n;

    if (len > 0 && line[len - 1] == '\r')
        len--;
    if (len == 0)
        return;

    if (send_line(c, line, len) < 0)
        return;

    n = wait_reply(c, reply, sizeof reply);
    if (n > 0) {
        fwrite(reply, 1, (size_t)n, stdout);
        fputc('\n', stdout);
        fflush(stdout);
    } else if (n == 0 && !g_stop) {
        fprintf(stderr, "нет ответа от сервера (таймаут)\n");
    }
}

int main(int argc, char **argv)
{
    client_ctx_t ctx;
    struct in_addr addr;
    char line[PROTO_MAX_MSG];
    size_t line_len = 0;
    int hold_fd, eof = 0;

    if (argc != 2) {
        fprintf(stderr, "использование: %s <локальный порт>\n", argv[0]);
        return 1;
    }
    if (inet_pton(AF_INET, SERVER_IP, &addr) != 1) {
        fprintf(stderr, "неверный SERVER_IP\n");
        return 1;
    }
    ctx.server_ip = ntohl(addr.s_addr);
    if (parse_port(argv[1], &ctx.local_port) < 0) {
        fprintf(stderr, "неверный порт: %s\n", argv[1]);
        return 1;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;   // без SA_RESTART, чтобы системные вызовы прерывались

    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGQUIT, &sa, NULL);

    // пустышка: занимает локальный порт (заодно проверяет, что он свободен)
    hold_fd = rawsock_reserve_port(ctx.local_port);
    if (hold_fd < 0)
        return 1;

    ctx.fd = rawsock_open();
    if (ctx.fd < 0) {
        rawsock_close(hold_fd);
        return 1;
    }

    while (!g_stop && !eof) {
        struct pollfd p = { STDIN_FILENO, POLLIN, 0 };
        char chunk[512];
        ssize_t n;
        int r = poll(&p, 1, STDIN_POLL_MS);

        if (r < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            break;
        }
        if (r == 0)
            continue;

        n = read(STDIN_FILENO, chunk, sizeof chunk);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            perror("read");
            break;
        }
        if (n == 0) {   // EOF (Ctrl+D)
            if (line_len > 0)
                handle_line(&ctx, line, line_len);
            eof = 1;
            break;
        }

        for (ssize_t i = 0; i < n && !g_stop; i++) {
            if (chunk[i] == '\n') {
                handle_line(&ctx, line, line_len);
                line_len = 0;
            } else {
                line[line_len++] = chunk[i];
                if (line_len == sizeof line) {   // слишком длинная строка, шлём как есть
                    handle_line(&ctx, line, line_len);
                    line_len = 0;
                }
            }
        }
    }

    // общий выход: EOF, сигнал или ошибка, везде сообщаем серверу о закрытии
    send_close(&ctx);
    rawsock_close(ctx.fd);
    rawsock_close(hold_fd);
    return 0;
}