#ifndef RAWSOCK_H
#define RAWSOCK_H

#include <stddef.h>
#include <stdint.h>
#include "packet.h"

// открывает raw-сокет IPPROTO_UDP; fd или -1
int rawsock_open(void);

// занимает UDP-порт обычным сокетом (bind) и никогда не читает из него
// ядро считает порт открытым и не шлёт ICMP Port Unreachable
// также гарантирует, что порт не занят кем-то другим; fd или -1
int rawsock_reserve_port(uint16_t port);

// отправляет UDP-датаграмму на dst_ip (host order); IP-заголовок добавляет ядро
// 0 = успех, -1 = ошибка
int rawsock_send_udp(int fd, uint32_t dst_ip,
                     uint16_t src_port, uint16_t dst_port,
                     const uint8_t *payload, size_t len);

// ждёт UDP-пакет с портом назначения want_dst_port
// want_src_port == 0 означает любой порт источника
// timeout_ms < 0 означает ждать бесконечно
// 1 = пакет получен, 0 = таймаут или прервано сигналом, -1 = ошибка
int rawsock_recv_udp(int fd, uint16_t want_dst_port, uint16_t want_src_port,
                     int timeout_ms, uint8_t *buf, size_t buf_cap,
                     udp_packet_view_t *out);

void rawsock_close(int fd);

#endif