#include "rawsock.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define SEND_BUF_SIZE 2048

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

int rawsock_open(void)
{
    int fd = socket(AF_INET, SOCK_RAW, IPPROTO_UDP);
    if (fd < 0) {
        perror("socket(SOCK_RAW)");
        if (errno == EPERM)
            fprintf(stderr, "нужны права root или CAP_NET_RAW\n");
    }
    return fd;
}

int rawsock_reserve_port(uint16_t port)
{
    struct sockaddr_in addr;
    int rcvbuf = 1;   // минимальный буфер, пустышка всё равно не читается
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0) {
        perror("socket(SOCK_DGRAM)");
        return -1;
    }
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof rcvbuf);

    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        fprintf(stderr, "bind порта %u: %s\n", port, strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

int rawsock_send_udp(int fd, uint32_t dst_ip,
                     uint16_t src_port, uint16_t dst_port,
                     const uint8_t *payload, size_t len)
{
    uint8_t seg[SEND_BUF_SIZE];
    struct sockaddr_in to;
    size_t n = build_udp_segment(seg, sizeof seg, src_port, dst_port, payload, len);

    if (n == 0)
        return -1;

    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(dst_ip);   // порт для raw-сокета ядро игнорирует

    if (sendto(fd, seg, n, 0, (struct sockaddr *)&to, sizeof to) < 0) {
        perror("sendto");
        return -1;
    }
    return 0;
}

int rawsock_recv_udp(int fd, uint16_t want_dst_port, uint16_t want_src_port,
                     int timeout_ms, uint8_t *buf, size_t buf_cap,
                     udp_packet_view_t *out)
{
    long deadline = (timeout_ms >= 0) ? now_ms() + timeout_ms : 0;

    for (;;) {
        struct pollfd p = { fd, POLLIN, 0 };
        int wait = -1;
        int r;
        ssize_t n;

        if (timeout_ms >= 0) {
            long left = deadline - now_ms();
            wait = (left > 0) ? (int)left : 0;
        }

        r = poll(&p, 1, wait);
        if (r < 0) {
            if (errno == EINTR)
                return 0;
            perror("poll");
            return -1;
        }
        if (r == 0)
            return 0;

        n = recvfrom(fd, buf, buf_cap, 0, NULL, NULL);
        if (n < 0) {
            if (errno == EINTR)
                return 0;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                continue;
            perror("recvfrom");
            return -1;
        }

        // raw-сокет видит весь UDP хоста, в том числе свои исходящие пакеты
        if (parse_ip_udp(buf, (size_t)n, out) < 0)
            continue;
        if (out->dst_port != want_dst_port)
            continue;
        if (want_src_port != 0 && out->src_port != want_src_port)
            continue;
        return 1;
    }
}

void rawsock_close(int fd)
{
    if (fd >= 0)
        close(fd);
}