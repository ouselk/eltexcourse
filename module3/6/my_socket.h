#ifndef MY_SOCKET_H
#define MY_SOCKET_H

#include <sys/types.h>

#define CHAT_PORT        51000
#define BROADCAST_ADDR   "255.255.255.255"
#define MAX_TEXT_LEN     512
#define MAX_PACKET_LEN   (MAX_TEXT_LEN + 32)
#define PACKET_DELIM     '|'
#define MSG_JOIN         0
#define MSG_TEXT         1
#define MSG_LEAVE        2

struct chat_packet {
    int  type;
    long sender_id;
    char text[MAX_TEXT_LEN];
};

/* Создает UDP-сокет с SO_BROADCAST и SO_REUSEADDR, биндит на CHAT_PORT.
 * Возвращает дескриптор или -1 при ошибке (errno выставлен). */
int create_socket();
/* Отправляет широковещательный пакет (sender_id = getpid()).
 * text может быть NULL (для JOIN/LEAVE).
 * Возвращает 0 при успехе, -1 при ошибке. */
int send_message(int sock, int type, const char *text);
/* Принимает один пакет и разбирает его.
 * Возвращает 0 при успехе, -1 при ошибке (EINTR тоже -1, смотри errno;
 * при битом пакете errno = EPROTO). */
int receive_message(int sock, struct chat_packet *pkt);

#endif /* MY_SOCKET_H */
