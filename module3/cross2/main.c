#include "driver.h"
#include "protocol.h"

#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <unistd.h>

// ---------- registry ----------

typedef struct {
    pid_t pid;
    int fd;
} driver_rec_t;

static driver_rec_t *recs;
static size_t nrecs;
static size_t caprecs;

static void reg_add(pid_t pid, int fd)
{
    if (nrecs == caprecs) {
        caprecs = caprecs ? caprecs * 2 : 8;
        recs = realloc(recs, caprecs * sizeof *recs);
        if (!recs) {
            perror("realloc");
            exit(1);
        }
    }
    recs[nrecs].pid = pid;
    recs[nrecs].fd = fd;
    nrecs++;
}

static driver_rec_t *reg_find(pid_t pid)
{
    for (size_t i = 0; i < nrecs; i++)
        if (recs[i].pid == pid)
            return &recs[i];
    return NULL;
}

// закрывает сокет (driver получает EOF и выходит), забирает зомби, убирает запись
static void reg_remove(pid_t pid)
{
    for (size_t i = 0; i < nrecs; i++) {
        if (recs[i].pid != pid)
            continue;
        close(recs[i].fd);
        waitpid(pid, NULL, 0);
        memmove(&recs[i], &recs[i + 1], (nrecs - i - 1) * sizeof *recs);
        nrecs--;
        return;
    }
}

static size_t reg_fds(int *out)
{
    for (size_t i = 0; i < nrecs; i++)
        out[i] = recs[i].fd;
    return nrecs;
}

static void reg_shutdown_all(void)
{
    msg_t m = { MSG_SHUTDOWN, 0 };

    for (size_t i = 0; i < nrecs; i++) {
        msg_send(recs[i].fd, &m);
        close(recs[i].fd);
        waitpid(recs[i].pid, NULL, 0);
    }
    nrecs = 0;
}

// ---------- CLI ----------

// 1 ответ получен, 0 driver умер, -1 нет ответа за 2 секунды или ошибка
static int request(const driver_rec_t *d, const msg_t *req, msg_t *resp)
{
    if (msg_send(d->fd, req) < 0)
        return 0;

    fd_set rfds;
    struct timeval tv = { 2, 0 };
    int r;
    for (;;) {
        FD_ZERO(&rfds);
        FD_SET(d->fd, &rfds);
        r = select(d->fd + 1, &rfds, NULL, NULL, &tv);
        if (r < 0 && errno == EINTR)
            continue;
        break;
    }
    if (r <= 0)
        return -1;

    return msg_recv(d->fd, resp) > 0 ? 1 : 0;
}

static void report_failure(pid_t pid, int rc)
{
    if (rc == 0) {
        printf("Driver %d died\n", pid);
        reg_remove(pid);
    } else {
        printf("Driver %d does not respond\n", pid);
    }
}

static void print_reply(const msg_t *m)
{
    switch (m->type) {
    case MSG_REPLY_OK:
        printf("OK\n");
        break;
    case MSG_REPLY_BUSY:
        printf("Busy %d\n", m->value);
        break;
    case MSG_REPLY_AVAILABLE:
        printf("Available\n");
        break;
    default:
        printf("Unexpected reply %d\n", m->type);
    }
}

static void cmd_create_driver(void)
{
    int *fds = malloc((nrecs + 1) * sizeof *fds);
    if (!fds) {
        perror("malloc");
        return;
    }
    size_t n = reg_fds(fds);

    int fd;
    pid_t pid = driver_spawn(&fd, fds, n);
    free(fds);
    if (pid < 0)
        return;

    // select не умеет работать с fd >= FD_SETSIZE
    if (fd >= FD_SETSIZE) {
        close(fd);
        waitpid(pid, NULL, 0);
        printf("Too many drivers\n");
        return;
    }

    reg_add(pid, fd);
    printf("Created driver %d\n", pid);
}

static void cmd_send_task(pid_t pid, int sec)
{
    driver_rec_t *d = reg_find(pid);
    if (!d) {
        printf("No such driver: %d\n", pid);
        return;
    }

    msg_t req = { MSG_SEND_TASK, sec };
    msg_t resp;
    int rc = request(d, &req, &resp);
    if (rc == 1)
        print_reply(&resp);
    else
        report_failure(pid, rc);
}

static void cmd_get_status(pid_t pid)
{
    driver_rec_t *d = reg_find(pid);
    if (!d) {
        printf("No such driver: %d\n", pid);
        return;
    }

    msg_t req = { MSG_GET_STATUS, 0 };
    msg_t resp;
    int rc = request(d, &req, &resp);
    if (rc == 1)
        print_reply(&resp);
    else
        report_failure(pid, rc);
}

static void cmd_get_drivers(void)
{
    if (nrecs == 0) {
        printf("No drivers\n");
        return;
    }

    msg_t req = { MSG_GET_STATUS, 0 };
    size_t i = 0;
    while (i < nrecs) {
        pid_t pid = recs[i].pid;
        msg_t resp;
        int rc = request(&recs[i], &req, &resp);
        if (rc == 1) {
            printf("%d: ", pid);
            print_reply(&resp);
            i++;
            continue;
        }
        report_failure(pid, rc);
        // при смерти запись удалена и на ее месте следующая
        if (rc != 0)
            i++;
    }
}

static int parse_int(const char *s, long *out)
{
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno || end == s || *end != '\0')
        return -1;
    *out = v;
    return 0;
}

static void handle_line(char *line)
{
    const char *sep = " \t\r";
    char *cmd = strtok(line, sep);
    if (!cmd)
        return;

    if (strcmp(cmd, "create_driver") == 0) {
        cmd_create_driver();
    } else if (strcmp(cmd, "send_task") == 0) {
        char *a = strtok(NULL, sep);
        char *b = strtok(NULL, sep);
        long pid, sec;
        if (!a || !b || strtok(NULL, sep) || parse_int(a, &pid) < 0 || parse_int(b, &sec) < 0
            || sec <= 0 || sec > INT_MAX) {
            printf("Usage: send_task <pid> <task_timer> (task_timer > 0)\n");
        } else {
            cmd_send_task(pid, sec);
        }
    } else if (strcmp(cmd, "get_status") == 0) {
        char *a = strtok(NULL, sep);
        long pid;
        if (!a || strtok(NULL, sep) || parse_int(a, &pid) < 0)
            printf("Usage: get_status <pid>\n");
        else
            cmd_get_status(pid);
    } else if (strcmp(cmd, "get_drivers") == 0) {
        cmd_get_drivers();
    } else {
        printf("Unknown command: %s\n", cmd);
        printf("Commands: create_driver, send_task <pid> <task_timer>, get_status <pid>, "
               "get_drivers\n");
    }
}

// читаем через read, а не fgets: буфер stdio мог бы прятать готовые строки от select
static char inbuf[4096];
static size_t inlen;

// 1 продолжать, 0 выйти (EOF), -1 ошибка
static int read_stdin(void)
{
    ssize_t n = read(STDIN_FILENO, inbuf + inlen, sizeof inbuf - inlen - 1);
    if (n < 0)
        return errno == EINTR ? 1 : -1;
    if (n == 0)
        return 0;
    inlen += n;

    char *start = inbuf;
    char *end = inbuf + inlen;
    char *nl;
    while ((nl = memchr(start, '\n', end - start))) {
        *nl = '\0';
        handle_line(start);
        start = nl + 1;
    }

    inlen = end - start;
    memmove(inbuf, start, inlen);
    // слишком длинная строка без перевода строки: выбрасываем
    if (inlen == sizeof inbuf - 1)
        inlen = 0;
    return 1;
}

static void cli_loop(void)
{
    for (;;) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(STDIN_FILENO, &rfds);
        int maxfd = STDIN_FILENO;
        for (size_t i = 0; i < nrecs; i++) {
            FD_SET(recs[i].fd, &rfds);
            if (recs[i].fd > maxfd)
                maxfd = recs[i].fd;
        }

        printf("> ");
        fflush(stdout);

        if (select(maxfd + 1, &rfds, NULL, NULL, NULL) < 0) {
            if (errno == EINTR)
                continue;
            perror("select");
            return;
        }

        // сокет driver'а читаем только когда ждем сообщения, значит сейчас это EOF
        size_t i = 0;
        while (i < nrecs) {
            if (FD_ISSET(recs[i].fd, &rfds)) {
                msg_t m;
                if (msg_recv(recs[i].fd, &m) <= 0) {
                    pid_t pid = recs[i].pid;
                    printf("\nDriver %d died\n", pid);
                    reg_remove(pid);
                    continue;
                }
            }
            i++;
        }

        // stdin последним: команды меняют реестр, а fd_set выше построен по старому
        if (FD_ISSET(STDIN_FILENO, &rfds) && read_stdin() <= 0)
            return;
    }
}

int main(void)
{
    // запись в закрытый сокет вернет EPIPE, а не убьет процесс
    signal(SIGPIPE, SIG_IGN);
    cli_loop();
    printf("\n");
    reg_shutdown_all();
    return 0;
}