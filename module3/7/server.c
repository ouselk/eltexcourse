#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/epoll.h>

#include "net.h"
#include "proto.h"

#define MAX_EVENTS 64
#define OUT_LIMIT  (1 << 20)   /* максимум неотправленных байт на клиента */

struct client {
    int            fd;
    uint32_t       id;
    int            dead;       /* помечен на удаление (удаляем в reap()) */
    struct parser  in;         /* накопление входящего кадра */
    uint8_t       *out;        /* очередь исходящих байт */
    size_t         out_len;    /* всего байт в очереди */
    size_t         out_off;    /* из них уже отправлено */
    struct client *next;
};

static volatile sig_atomic_t running = 1;
static int epfd = -1;
static struct client *clients = NULL;
static uint32_t next_id = 1;

static void on_signal(int sig)
{
    (void)sig;
    running = 0;
}

static void epoll_update(struct client *c, int want_out)
{
    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN | (want_out ? EPOLLOUT : 0);
    ev.data.ptr = c;
    epoll_ctl(epfd, EPOLL_CTL_MOD, c->fd, &ev);
}

/* Отправляет данные клиенту: сразу, сколько позволит сокет,
 * остаток кладёт в очередь и включает EPOLLOUT.
 * При ошибке или переполнении очереди только помечает клиента dead. */
static void queue_send(struct client *c, const uint8_t *data, size_t len)
{
    size_t off = 0;

    if (c->out_len == c->out_off) {         /* очередь пуста: пробуем сразу */
        c->out_len = c->out_off = 0;
        while (off < len) {
            ssize_t n = send(c->fd, data + off, len - off, MSG_NOSIGNAL);
            if (n > 0) {
                off += (size_t)n;
                continue;
            }
            if (n < 0 && errno == EINTR)
                continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                break;
            c->dead = 1;
            return;
        }
        if (off == len)
            return;
    }

    size_t rest = len - off;
    if (c->out_len - c->out_off + rest > OUT_LIMIT) {
        fprintf(stderr, "[server] клиент %u слишком медленный, отключаем\n", c->id);
        c->dead = 1;
        return;
    }

    if (c->out_off > 0) {                   /* выкидываем уже отправленное */
        memmove(c->out, c->out + c->out_off, c->out_len - c->out_off);
        c->out_len -= c->out_off;
        c->out_off = 0;
    }

    uint8_t *p = realloc(c->out, c->out_len + rest);
    if (p == NULL) {
        c->dead = 1;
        return;
    }
    c->out = p;
    memcpy(c->out + c->out_len, data + off, rest);
    c->out_len += rest;
    epoll_update(c, 1);
}

static void flush_out(struct client *c)
{
    while (c->out_off < c->out_len) {
        ssize_t n = send(c->fd, c->out + c->out_off,
                         c->out_len - c->out_off, MSG_NOSIGNAL);
        if (n > 0) {
            c->out_off += (size_t)n;
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return;
        c->dead = 1;
        return;
    }
    c->out_len = c->out_off = 0;
    epoll_update(c, 0);
}

/* Рассылает кадр всем клиентам, кроме except (может быть NULL). */
static void broadcast(const struct client *except, uint8_t type, uint32_t id,
                      const void *payload, uint32_t len)
{
    uint8_t buf[MAX_FRAME_LEN];
    size_t n = frame_encode(buf, type, id, payload, len);

    for (struct client *c = clients; c != NULL; c = c->next)
        if (c != except && !c->dead)
            queue_send(c, buf, n);
}

/* Удаляет помеченных клиентов и рассылает остальным LEAVE.
 * LEAVE может пометить ещё кого-то (переполнение очереди) - повторяем. */
static void reap(void)
{
    int again;

    do {
        again = 0;
        struct client **pp = &clients;

        while (*pp != NULL) {
            struct client *c = *pp;

            if (!c->dead) {
                pp = &c->next;
                continue;
            }

            *pp = c->next;
            epoll_ctl(epfd, EPOLL_CTL_DEL, c->fd, NULL);
            close(c->fd);
            uint32_t id = c->id;
            free(c->out);
            free(c);

            printf("[server] клиент %u отключился\n", id);
            fflush(stdout);
            broadcast(NULL, MSG_LEAVE, id, NULL, 0);
            again = 1;
        }
    } while (again);
}

static void handle_frame(struct client *src, const struct frame *f)
{
    switch (f->type) {
    case MSG_TEXT:
        if (f->len > MAX_TEXT_LEN) {
            src->dead = 1;
            return;
        }
        broadcast(src, MSG_TEXT, src->id, f->payload, f->len);
        break;

    case MSG_FILE: {
        char name[MAX_FILENAME_LEN + 1];
        const uint8_t *data;
        size_t size;

        if (file_payload_decode(f, name, sizeof(name), &data, &size) < 0) {
            src->dead = 1;
            return;
        }
        printf("[server] клиент %u шлёт файл \"%s\" (%zu байт)\n",
               src->id, name, size);
        fflush(stdout);
        broadcast(src, MSG_FILE, src->id, f->payload, f->len);
        break;
    }

    default:    /* JOIN/LEAVE клиенты слать не имеют права */
        src->dead = 1;
    }
}

static void handle_read(struct client *c)
{
    uint8_t buf[4096];
    ssize_t n = recv(c->fd, buf, sizeof(buf), 0);

    if (n == 0) {
        c->dead = 1;
        return;
    }
    if (n < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            perror("recv");
            c->dead = 1;
        }
        return;
    }

    size_t off = 0;
    while (off < (size_t)n && !c->dead) {
        size_t used;
        int r = parser_feed(&c->in, buf + off, (size_t)n - off, &used);
        off += used;

        if (r < 0) {
            fprintf(stderr, "[server] клиент %u: ошибка протокола\n", c->id);
            c->dead = 1;
        } else if (r == 1) {
            handle_frame(c, &c->in.f);
        }
    }
}

static void handle_accept(int lfd)
{
    for (;;) {
        int fd = accept(lfd, NULL, NULL);
        if (fd < 0) {
            if (errno == EINTR)
                continue;
            if (errno != EAGAIN && errno != EWOULDBLOCK)
                perror("accept");
            return;
        }

        struct client *c = calloc(1, sizeof(*c));
        if (c == NULL || net_set_nonblocking(fd) < 0) {
            close(fd);
            free(c);
            continue;
        }

        c->fd = fd;
        c->id = next_id++;
        parser_init(&c->in);

        struct epoll_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.events = EPOLLIN;
        ev.data.ptr = c;
        if (epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &ev) < 0) {
            perror("epoll_ctl(ADD)");
            close(fd);
            free(c);
            continue;
        }

        c->next = clients;
        clients = c;

        printf("[server] клиент %u подключился\n", c->id);
        fflush(stdout);
        broadcast(c, MSG_JOIN, c->id, NULL, 0);
    }
}

int main(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    int lfd = net_listen();
    if (lfd < 0)
        return EXIT_FAILURE;
    net_set_nonblocking(lfd);

    epfd = epoll_create1(0);
    if (epfd < 0) {
        perror("epoll_create1");
        close(lfd);
        return EXIT_FAILURE;
    }

    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN;
    ev.data.ptr = NULL;                 /* NULL = listen-сокет */
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, lfd, &ev) < 0) {
        perror("epoll_ctl(listen)");
        close(lfd);
        close(epfd);
        return EXIT_FAILURE;
    }

    printf("[server] слушаю %s:%d\n", SERVER_ADDR, SERVER_PORT);
    fflush(stdout);

    struct epoll_event events[MAX_EVENTS];

    while (running) {
        int n = epoll_wait(epfd, events, MAX_EVENTS, -1);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            perror("epoll_wait");
            break;
        }

        for (int i = 0; i < n; i++) {
            struct client *c = events[i].data.ptr;
            uint32_t e = events[i].events;

            if (c == NULL) {
                handle_accept(lfd);
                continue;
            }
            if (c->dead)
                continue;

            if (e & EPOLLIN)
                handle_read(c);
            if (!c->dead && (e & EPOLLOUT))
                flush_out(c);
            if (!c->dead && (e & (EPOLLERR | EPOLLHUP)) && !(e & EPOLLIN))
                c->dead = 1;
        }

        reap();     /* удаляем только после обработки всей пачки событий */
    }

    while (clients != NULL) {
        struct client *c = clients;
        clients = c->next;
        close(c->fd);
        free(c->out);
        free(c);
    }
    close(lfd);
    close(epfd);
    printf("[server] остановлен\n");
    return EXIT_SUCCESS;
}