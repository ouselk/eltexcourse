#include "packet.h"

#include <arpa/inet.h>
#include <netinet/ip.h>
#include <netinet/udp.h>
#include <stdio.h>
#include <string.h>

size_t build_udp_segment(uint8_t *out, size_t out_cap,
                         uint16_t src_port, uint16_t dst_port,
                         const uint8_t *payload, size_t payload_len)
{
    struct udphdr h;
    size_t total = sizeof h + payload_len;

    if (total > out_cap || total > 65535)
        return 0;

    memset(&h, 0, sizeof h);
    h.source = htons(src_port);
    h.dest   = htons(dst_port);
    h.len    = htons((uint16_t)total);
    h.check  = 0;   // контрольную сумму не считаем

    memcpy(out, &h, sizeof h);
    if (payload_len > 0)
        memcpy(out + sizeof h, payload, payload_len);
    return total;
}

int parse_ip_udp(const uint8_t *buf, size_t len, udp_packet_view_t *out)
{
    struct iphdr ip;
    struct udphdr udp;
    size_t ihl, total, udp_len;

    if (len < sizeof ip)
        return -1;
    memcpy(&ip, buf, sizeof ip);

    ihl = (size_t)(buf[0] & 0x0F) * 4;
    if ((buf[0] >> 4) != 4 || ihl < sizeof ip)
        return -1;
    if (ip.protocol != IPPROTO_UDP)
        return -1;
    if (ntohs(ip.frag_off) & 0x3FFF)   // фрагменты не собираем
        return -1;

    total = ntohs(ip.tot_len);
    if (total > len || total < ihl + sizeof udp)
        return -1;

    memcpy(&udp, buf + ihl, sizeof udp);
    udp_len = ntohs(udp.len);
    if (udp_len < sizeof udp || ihl + udp_len > total)
        return -1;

    out->src_ip      = ntohl(ip.saddr);
    out->dst_ip      = ntohl(ip.daddr);
    out->src_port    = ntohs(udp.source);
    out->dst_port    = ntohs(udp.dest);
    out->payload     = buf + ihl + sizeof udp;
    out->payload_len = udp_len - sizeof udp;
    return 0;
}

// ---- прикладной протокол ----

size_t proto_encode_data(uint8_t *out, size_t cap, const char *text, size_t len)
{
    if (len + 1 > cap)
        return 0;
    out[0] = MSG_DATA;
    if (len > 0)
        memcpy(out + 1, text, len);
    return len + 1;
}

size_t proto_encode_close(uint8_t *out, size_t cap)
{
    if (cap < 1)
        return 0;
    out[0] = MSG_CLOSE;
    return 1;
}

int proto_decode(const uint8_t *payload, size_t len, proto_msg_t *out)
{
    if (len < 1)
        return -1;
    if (payload[0] != MSG_DATA && payload[0] != MSG_CLOSE)
        return -1;

    out->type = payload[0];
    out->data = payload + 1;
    out->len  = (payload[0] == MSG_DATA) ? len - 1 : 0;
    return 0;
}

int proto_format_reply(uint8_t *out, size_t cap,
                       const uint8_t *msg, size_t msg_len, uint64_t seq)
{
    char num[24];
    int digits = snprintf(num, sizeof num, "%llu", (unsigned long long)seq);
    size_t total = msg_len + 1 + (size_t)digits;

    if (total > cap)
        return -1;

    if (msg_len > 0)
        memcpy(out, msg, msg_len);
    out[msg_len] = ' ';
    memcpy(out + msg_len + 1, num, (size_t)digits);
    return (int)total;
}