#ifndef PACKET_H
#define PACKET_H

#include <stddef.h>
#include <stdint.h>

#define SERVER_IP   "127.0.0.1"
#define SERVER_PORT 11111

// разобранный входящий UDP-пакет; все числа в host order
typedef struct {
    uint32_t src_ip;
    uint16_t src_port;
    uint32_t dst_ip;
    uint16_t dst_port;
    const uint8_t *payload;   // указывает внутрь исходного буфера
    size_t payload_len;
} udp_packet_view_t;

// собирает UDP-сегмент (заголовок + нагрузка), checksum = 0
// возвращает длину сегмента или 0, если не влезает в out_cap
size_t build_udp_segment(uint8_t *out, size_t out_cap,
                         uint16_t src_port, uint16_t dst_port,
                         const uint8_t *payload, size_t payload_len);

// разбирает буфер, полученный с raw-сокета (IP-заголовок + UDP)
// 0 = успех, -1 = чужой или битый пакет
int parse_ip_udp(const uint8_t *buf, size_t len, udp_packet_view_t *out);


// ---- прикладной протокол ----

#define PROTO_MAX_MSG 1024

// запрос клиента: 1 байт типа + текст (для DATA)
// ответ сервера: просто текст "<сообщение> <номер>"
enum { MSG_DATA = 0x01, MSG_CLOSE = 0x02 };

typedef struct {
    uint8_t type;
    const uint8_t *data;   // текст для DATA, для CLOSE пусто
    size_t len;
} proto_msg_t;

// возвращают длину закодированного сообщения или 0, если не влезло
size_t proto_encode_data(uint8_t *out, size_t cap, const char *text, size_t len);
size_t proto_encode_close(uint8_t *out, size_t cap);

// 0 = успех, -1 = пустая нагрузка или неизвестный тип
int proto_decode(const uint8_t *payload, size_t len, proto_msg_t *out);

// формирует "<msg> <seq>" без завершающего нуля; длина или -1, если не влезло
int proto_format_reply(uint8_t *out, size_t cap,
                       const uint8_t *msg, size_t msg_len, uint64_t seq);

#endif