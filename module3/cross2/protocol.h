#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>

typedef enum {
    MSG_SEND_TASK,
    MSG_GET_STATUS,
    MSG_SHUTDOWN,
    MSG_REPLY_OK,
    MSG_REPLY_BUSY,
    MSG_REPLY_AVAILABLE
} msg_type_t;

// value: секунды (для SEND_TASK и REPLY_BUSY), иначе 0
typedef struct {
    int32_t type;
    int32_t value;
} msg_t;

// 0 при успехе, -1 при ошибке (в том числе если собеседник закрыл сокет)
int msg_send(int fd, const msg_t *m);

// 1 при успехе, 0 если собеседник закрыл сокет (EOF), -1 при ошибке
int msg_recv(int fd, msg_t *m);

#endif