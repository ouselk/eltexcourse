#include <arpa/inet.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "packet.h"
#include "rawsock.h"

#define RECV_TIMEOUT_MS 1000   // чтобы регулярно проверять g_stop

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

#define BUCKETS 256

typedef struct entry {
    uint32_t ip;
    uint16_t port;
    uint64_t counter;
    struct entry *next;
} entry_t;

// счётчики сообщений по клиентам; клиент = (ip, port)
typedef struct session_table {
    entry_t *buckets[BUCKETS];
} session_table_t;

static size_t bucket_of(uint32_t ip, uint16_t port)
{
    uint32_t h = ip * 2654435761u ^ (uint32_t)port * 40503u;
    return h % BUCKETS;
}

static void session_table_destroy(session_table_t *t)
{
    if (!t)
        return;
    for (size_t i = 0; i < BUCKETS; i++) {
        entry_t *e = t->buckets[i];
        while (e) {
            entry_t *next = e->next;
            free(e);
            e = next;
        }
    }
    free(t);
}

static uint64_t session_table_next(session_table_t *t, uint32_t ip, uint16_t port)
{
    size_t b = bucket_of(ip, port);
    entry_t *e;

    for (e = t->buckets[b]; e; e = e->next)
        if (e->ip == ip && e->port == port)
            return ++e->counter;

    e = calloc(1, sizeof *e);
    if (!e)
        return 0;
    e->ip = ip;
    e->port = port;
    e->next = t->buckets[b];
    t->buckets[b] = e;
    return ++e->counter;
}

static bool session_table_remove(session_table_t *t, uint32_t ip, uint16_t port)
{
    entry_t **pp = &t->buckets[bucket_of(ip, port)];

    while (*pp) {
        entry_t *e = *pp;
        if (e->ip == ip && e->port == port) {
            *pp = e->next;
            free(e);
            return true;
        }
        pp = &e->next;
    }
    return false;
}

static void handle_packet(int fd, session_table_t *t, const udp_packet_view_t *pkt)
{
    proto_msg_t msg;

    if (proto_decode(pkt->payload, pkt->payload_len, &msg) < 0)
        return;

    if (msg.type == MSG_DATA) {
        uint8_t reply[PROTO_MAX_MSG + 32];
        uint64_t seq;
        int n;

        if (msg.len > PROTO_MAX_MSG)
            return;

        seq = session_table_next(t, pkt->src_ip, pkt->src_port);
        if (seq == 0)
            return;

        n = proto_format_reply(reply, sizeof reply, msg.data, msg.len, seq);
        if (n < 0)
            return;

        fprintf(stderr, "Клиент %u %.*s\n", pkt->src_port, n, (const char *)reply);
        // отвечаем с порта сервера на ip:port клиента
        rawsock_send_udp(fd, pkt->src_ip, pkt->dst_port, pkt->src_port,
                         reply, (size_t)n);
    } else if (msg.type == MSG_CLOSE) {
        if (session_table_remove(t, pkt->src_ip, pkt->src_port))
            fprintf(stderr, "Клиент %u закрыл сессию\n", pkt->src_port);
    }
}

int main(void)
{
    uint8_t buf[2048];
    udp_packet_view_t pkt;
    session_table_t *table;
    int raw_fd, hold_fd;

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);

    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGQUIT, &sa, NULL);

    // пустышка: порт занят обычным сокетом, ICMP Port Unreachable не отправляется
    hold_fd = rawsock_reserve_port(SERVER_PORT);
    if (hold_fd < 0)
        return 1;

    raw_fd = rawsock_open();
    if (raw_fd < 0) {
        rawsock_close(hold_fd);
        return 1;
    }

    table = calloc(1, sizeof *table);
    if (!table) {
        fprintf(stderr, "не хватило памяти\n");
        rawsock_close(raw_fd);
        rawsock_close(hold_fd);
        return 1;
    }

    fprintf(stderr, "сервер слушает UDP-порт %d\n", SERVER_PORT);

    while (!g_stop) {
        int r = rawsock_recv_udp(raw_fd, SERVER_PORT, 0, RECV_TIMEOUT_MS,
                                 buf, sizeof buf, &pkt);
        if (r == 1)
            handle_packet(raw_fd, table, &pkt);
        else if (r < 0)
            break;
    }

    fprintf(stderr, "сервер завершает работу\n");
    session_table_destroy(table);
    rawsock_close(raw_fd);
    rawsock_close(hold_fd);
    return 0;
}