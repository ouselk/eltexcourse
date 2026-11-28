#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <netinet/udp.h>
#include <arpa/inet.h>

#define BUF_SIZE 65536

static volatile sig_atomic_t running = 1;

static void on_signal(int sig)
{
    (void)sig;
    running = 0;
}

struct filter {
    int      has_ip_src;
    int      has_ip_dst;
    int      has_sport;
    int      has_dport;
    int      has_any_port;
    in_addr_t ip_src;      /* сетевой порядок */
    in_addr_t ip_dst;      /* сетевой порядок */
    uint16_t sport;        /* сетевой порядок */
    uint16_t dport;        /* сетевой порядок */
    uint16_t any_port;     /* сетевой порядок */
};

static int parse_port(const char *s, uint16_t *out)
{
    char *end;
    long v = strtol(s, &end, 10);
    if (*s == '\0' || *end != '\0' || v < 0 || v > 65535)
        return -1;
    *out = htons((uint16_t)v);
    return 0;
}

static int parse_filter_args(int argc, char **argv, struct filter *f)
{
    memset(f, 0, sizeof(*f));

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (strcmp(a, "chat") == 0) {
            f->has_ip_dst = 1;
            f->ip_dst = inet_addr("255.255.255.255");
            f->has_sport = 1;
            f->sport = htons(51000);
            f->has_dport = 1;
            f->dport = htons(51000);
        } else if (strcmp(a, "dns") == 0) {
            f->has_any_port = 1;
            f->any_port = htons(53);
        } else if (strncmp(a, "ip_src=", 7) == 0) {
            struct in_addr addr;
            if (inet_pton(AF_INET, a + 7, &addr) != 1) {
                fprintf(stderr, "Неверный адрес: %s\n", a + 7);
                return -1;
            }
            f->has_ip_src = 1;
            f->ip_src = addr.s_addr;
        } else if (strncmp(a, "ip_dst=", 7) == 0) {
            struct in_addr addr;
            if (inet_pton(AF_INET, a + 7, &addr) != 1) {
                fprintf(stderr, "Неверный адрес: %s\n", a + 7);
                return -1;
            }
            f->has_ip_dst = 1;
            f->ip_dst = addr.s_addr;
        } else if (strncmp(a, "src_port=", 9) == 0) {
            if (parse_port(a + 9, &f->sport) < 0) {
                fprintf(stderr, "Неверный порт: %s\n", a + 9);
                return -1;
            }
            f->has_sport = 1;
        } else if (strncmp(a, "dst_port=", 9) == 0) {
            if (parse_port(a + 9, &f->dport) < 0) {
                fprintf(stderr, "Неверный порт: %s\n", a + 9);
                return -1;
            }
            f->has_dport = 1;
        } else {
            fprintf(stderr, "Неизвестный аргумент: %s\n"
                            "Использование: %s [chat | dns | ip_src=A | ip_dst=A | "
                            "src_port=N | dst_port=N] ...\n", a, argv[0]);
            return -1;
        }
    }
    return 0;
}

static void print_filter(const struct filter *f)
{
    char buf[INET_ADDRSTRLEN];
    int any = 0;

    printf("Фильтр: ");
    if (f->has_ip_src) {
        inet_ntop(AF_INET, &f->ip_src, buf, sizeof(buf));
        printf("%sip_src=%s", any++ ? " И " : "", buf);
    }
    if (f->has_ip_dst) {
        inet_ntop(AF_INET, &f->ip_dst, buf, sizeof(buf));
        printf("%sip_dst=%s", any++ ? " И " : "", buf);
    }
    if (f->has_sport)
        printf("%ssrc_port=%u", any++ ? " И " : "", ntohs(f->sport));
    if (f->has_dport)
        printf("%sdst_port=%u", any++ ? " И " : "", ntohs(f->dport));
    if (f->has_any_port)
        printf("%s(src_port=%u ИЛИ dst_port=%u)", any++ ? " И " : "",
               ntohs(f->any_port), ntohs(f->any_port));
    if (!any)
        printf("нет (выводятся все пакеты)");
    printf("\n");
}

static int filter_match(const struct filter *f, const struct iphdr *ip,
                        const struct udphdr *udp)
{
    uint16_t sp = udp->source;
    uint16_t dp = udp->dest;

    if (f->has_ip_src && ip->saddr != f->ip_src)
        return 0;
    if (f->has_ip_dst && ip->daddr != f->ip_dst)
        return 0;
    if (f->has_sport && sp != f->sport)
        return 0;
    if (f->has_dport && dp != f->dport)
        return 0;
    if (f->has_any_port && sp != f->any_port && dp != f->any_port)
        return 0;
    return 1;
}

static void hex_dump(const unsigned char *data, size_t len)
{
    for (size_t i = 0; i < len; i += 16) {
        printf("    %04zx  ", i);
        for (size_t j = 0; j < 16; j++) {
            if (i + j < len)
                printf("%02x ", data[i + j]);
            else
                printf("   ");
            if (j == 7)
                printf(" ");
        }
        printf(" |");
        for (size_t j = 0; j < 16 && i + j < len; j++) {
            unsigned char c = data[i + j];
            putchar((c >= 32 && c < 127) ? c : '.');
        }
        printf("|\n");
    }
}

static void print_ip_header(const struct iphdr *ip)
{
    char src[INET_ADDRSTRLEN], dst[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &ip->saddr, src, sizeof(src));
    inet_ntop(AF_INET, &ip->daddr, dst, sizeof(dst));

    printf("  [IP header]\n");
    printf("    IP_SRC          : %s\n", src);
    printf("    IP_DST          : %s\n", dst);
}

static void print_udp_header(const struct udphdr *udp)
{
    printf("  [UDP header]\n");
    printf("    Source port     : %u\n", ntohs(udp->source));
    printf("    Dest port       : %u\n", ntohs(udp->dest));
    printf("    Length          : %u\n", ntohs(udp->len));
}


int main(int argc, char **argv)
{
    struct filter flt;
    if (parse_filter_args(argc, argv, &flt) < 0)
        return 1;

    unsigned char *buf = malloc(BUF_SIZE);
    if (!buf) {
        perror("malloc");
        return 1;
    }

    int sock = socket(AF_INET, SOCK_RAW, IPPROTO_UDP);
    if (sock < 0) {
        fprintf(stderr, "socket: %s\n", strerror(errno));
        if (errno == EPERM)
            fprintf(stderr, "Нужны права root (sudo) или CAP_NET_RAW.\n");
        free(buf);
        return 1;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    print_filter(&flt);
    printf("Слушаем UDP-трафик (Ctrl+C для выхода)...\n\n");
    fflush(stdout);

    struct timespec t_start, t_end;
    clock_gettime(CLOCK_MONOTONIC, &t_start);

    unsigned long shown = 0, total = 0;

    while (running) {
        ssize_t n = recvfrom(sock, buf, BUF_SIZE, 0, NULL, NULL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            perror("recvfrom");
            break;
        }

        if (n < sizeof(struct iphdr))
            continue;

        struct iphdr *ip = (struct iphdr *)buf;
        size_t ip_len = ip->ihl * 4;

        if (ip_len < sizeof(struct iphdr) ||
            n < ip_len + sizeof(struct udphdr))
            continue;
        total++;

        struct udphdr *udp = (struct udphdr *)(buf + ip_len);

        if (!filter_match(&flt, ip, udp))
            continue;

        const unsigned char *payload = buf + ip_len + sizeof(struct udphdr);
        size_t payload_len = n - ip_len - sizeof(struct udphdr);

        printf("==================== Packet #%lu (%zd bytes) ====================\n",
               ++shown, n);
        print_ip_header(ip);
        print_udp_header(udp);

        printf("  [Payload] %zu bytes\n", payload_len);
        if (payload_len > 0)
            hex_dump(payload, payload_len);

  //      printf("  [Raw packet: IP + UDP + data]\n");
  //      hex_dump(buf, (size_t)n);
 //       printf("\n");
        fflush(stdout);
    }

    clock_gettime(CLOCK_MONOTONIC, &t_end);
    double elapsed = (t_end.tv_sec - t_start.tv_sec) +
                     (t_end.tv_nsec - t_start.tv_nsec) / 1e9;

    long secs = elapsed;
    printf("\nПакетов принято: %lu, выведено (после фильтра): %lu\n", total, shown);
    printf("Время захвата: %.3f с (%02ld:%02ld:%02ld)\n", elapsed,
           secs / 3600, (secs / 60) % 60, secs % 60);

    close(sock);
    free(buf);
    return 0;
}