#include "protocol.h"

#include <errno.h>
#include <unistd.h>

int msg_send(int fd, const msg_t *m)
{
    const char *p = (const char *)m;
    size_t done = 0;

    while (done < sizeof(msg_t)) {
        ssize_t n = write(fd, p + done, sizeof(msg_t) - done);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        done += n;
    }
    return 0;
}

int msg_recv(int fd, msg_t *m)
{
    char *p = (char *)m;
    size_t done = 0;

    while (done < sizeof(msg_t)) {
        ssize_t n = read(fd, p + done, sizeof(msg_t) - done);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        // EOF, в том числе посреди сообщения
        if (n == 0)
            return 0;
        done += n;
    }
    return 1;
}