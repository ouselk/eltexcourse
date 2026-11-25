#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "my_socket.h"

int create_socket()
{
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        perror("socket");
        return -1;
    }

    int on = 1;

    /* Разрешаем отправку на broadcast-адрес */
    if (setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on)) < 0) {
        perror("setsockopt(SO_BROADCAST)");
        close(sock);
        return -1;
    }

    /* Несколько клиентов на одной машине слушают один и тот же порт */
    if (setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)) < 0) {
        perror("setsockopt(SO_REUSEADDR)");
        close(sock);
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(CHAT_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(sock);
        return -1;
    }

    return sock;
}

int send_message(int sock, int type, const char *text)
{
    char buf[MAX_PACKET_LEN];

    if (text == NULL)
        text = "";

    int len = snprintf(buf, sizeof(buf), "%d%c%ld%c%s",
                       type, PACKET_DELIM, (long)getpid(), PACKET_DELIM, text);
    if (len < 0 || (size_t)len >= sizeof(buf)) {
        errno = EMSGSIZE;
        return -1;
    }

    struct sockaddr_in dest;
    memset(&dest, 0, sizeof(dest));
    dest.sin_family = AF_INET;
    dest.sin_port   = htons(CHAT_PORT);
    if (inet_pton(AF_INET, BROADCAST_ADDR, &dest.sin_addr) != 1) {
        errno = EINVAL;
        return -1;
    }

    if (sendto(sock, buf, (size_t)len, 0,
               (struct sockaddr *)&dest, sizeof(dest)) < 0)
        return -1;

    return 0;
}


int receive_message(int sock, struct chat_packet *pkt)
{
    char buf[MAX_PACKET_LEN + 1];

    ssize_t n = recvfrom(sock, buf, MAX_PACKET_LEN, 0, NULL, NULL);
    if (n < 0)
        return -1;
    buf[n] = '\0';

    char *end;

    long type = strtol(buf, &end, 10);
    if (end == buf || *end != PACKET_DELIM) {
        errno = EPROTO;
        return -1;
    }

    char *p = end + 1;
    long pid = strtol(p, &end, 10);
    if (end == p || *end != PACKET_DELIM) {
        errno = EPROTO;
        return -1;
    }

    if (type < MSG_JOIN || type > MSG_LEAVE) {
        errno = EPROTO;
        return -1;
    }

    pkt->type = type;
    pkt->sender_id = pid;
    strncpy(pkt->text, end + 1, MAX_TEXT_LEN - 1);
    pkt->text[MAX_TEXT_LEN - 1] = '\0';

    return 0;
}