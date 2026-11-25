#ifndef NET_H
#define NET_H

#include <stddef.h>

#define SERVER_ADDR    "127.0.0.1"
#define SERVER_PORT    51000
#define LISTEN_BACKLOG 16

/* Создаёт TCP-сокет, SO_REUSEADDR, bind на SERVER_ADDR:SERVER_PORT, listen.
 * Возвращает дескриптор или -1 (errno выставлен, perror уже вызван). */
int net_listen(void);

/* Создаёт TCP-сокет и подключается к SERVER_ADDR:SERVER_PORT.
 * Возвращает дескриптор или -1 (perror уже вызван). */
int net_connect(void);

/* Переводит дескриптор в неблокирующий режим. 0 или -1. */
int net_set_nonblocking(int fd);

/* Отправляет ровно len байт (для блокирующего сокета), повторяет при EINTR
 * и частичной отправке. MSG_NOSIGNAL вместо SIGPIPE. 0 или -1. */
int send_all(int fd, const void *buf, size_t len);

#endif /* NET_H */