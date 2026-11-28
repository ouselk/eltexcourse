#define _POSIX_C_SOURCE 200809L

#include "driver.h"
#include "protocol.h"

#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

// ---------- время ----------

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static struct timeval ms_to_timeval(int64_t ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return tv;
}

// округление вверх, чтобы не показывать Busy 0 пока задача еще идет
static int ms_to_sec_ceil(int64_t ms)
{
    return (ms + 999) / 1000;
}

// ---------- состояние ----------

// флага занятости нет: статус всегда вычисляется из busy_until_ms и текущего времени
static int64_t remaining_ms(int64_t busy_until_ms, int64_t now)
{
    return busy_until_ms > now ? busy_until_ms - now : 0;
}

static bool assign(int64_t *busy_until_ms, int sec, int64_t now)
{
    if (remaining_ms(*busy_until_ms, now) > 0)
        return false;
    *busy_until_ms = now + sec * 1000LL;
    return true;
}

// ---------- процесс ----------

static void driver_handle_msg(int sock, int64_t *busy_until_ms, const msg_t *m)
{
    int64_t now = now_ms();
    int64_t rem = remaining_ms(*busy_until_ms, now);
    msg_t reply = { MSG_REPLY_AVAILABLE, 0 };

    switch (m->type) {
    case MSG_SEND_TASK:
        if (assign(busy_until_ms, m->value, now)) {
            reply.type = MSG_REPLY_OK;
        } else {
            reply.type = MSG_REPLY_BUSY;
            reply.value = ms_to_sec_ceil(rem);
        }
        break;
    case MSG_GET_STATUS:
        if (rem > 0) {
            reply.type = MSG_REPLY_BUSY;
            reply.value = ms_to_sec_ceil(rem);
        }
        break;
    case MSG_SHUTDOWN:
        _exit(0);
    default:
        return;
    }

    if (msg_send(sock, &reply) < 0)
        _exit(1);
}

static void driver_main(int sock)
{
    int64_t busy_until_ms = 0;

    for (;;) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(sock, &rfds);

        int64_t rem = remaining_ms(busy_until_ms, now_ms());
        int r;
        if (rem > 0) {
            // занят: спим до команды или до конца задачи
            struct timeval tv = ms_to_timeval(rem);
            r = select(sock + 1, &rfds, NULL, NULL, &tv);
        } else {
            // свободен: спим до команды
            r = select(sock + 1, &rfds, NULL, NULL, NULL);
        }

        if (r < 0) {
            if (errno == EINTR)
                continue;
            _exit(1);
        }
        // таймаут: задача закончилась, статус на следующем шаге вычислится сам
        if (r == 0)
            continue;

        msg_t m;
        // EOF или ошибка: CLI закрыл сокет или умер
        if (msg_recv(sock, &m) <= 0)
            _exit(0);
        driver_handle_msg(sock, &busy_until_ms, &m);
    }
}

pid_t driver_spawn(int *parent_fd, const int *fds_to_close, size_t n)
{
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0) {
        perror("socketpair");
        return -1;
    }

    // чтобы буфер stdout не продублировался в ребенке
    fflush(stdout);

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        close(sv[0]);
        close(sv[1]);
        return -1;
    }

    if (pid == 0) {
        // Ctrl-C должен останавливать только CLI
        signal(SIGINT, SIG_IGN);
        close(sv[0]);
        // сокеты других driver'ов, иначе EOF у них не сработает
        for (size_t i = 0; i < n; i++)
            close(fds_to_close[i]);
        close(STDIN_FILENO);
        driver_main(sv[1]);
    }

    close(sv[1]);
    *parent_fd = sv[0];
    return pid;
}