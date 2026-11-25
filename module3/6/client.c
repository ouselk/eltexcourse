#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <poll.h>

#include "my_socket.h"

static volatile sig_atomic_t running = 1;

static void on_signal(int sig)
{
    running = 0;
}

static void handle_incoming(int sock, long my_id)
{
    struct chat_packet pkt;

    if (receive_message(sock, &pkt) < 0) {
        if (errno != EINTR && errno != EPROTO)
            perror("receive_message");
        return;
    }

    if (pkt.sender_id == my_id)
        return;

    switch (pkt.type) {
    case MSG_JOIN:
        printf("[*] %ld присоединился к чату\n", pkt.sender_id);
        break;
    case MSG_LEAVE:
        printf("[*] %ld покинул чат\n", pkt.sender_id);
        break;
    case MSG_TEXT:
        printf("[%ld]: %s\n", pkt.sender_id, pkt.text);
        break;
    }
    fflush(stdout);
}

static void handle_stdin(int sock)
{
    static char line[MAX_TEXT_LEN];
    static size_t len = 0;
    char chunk[256];

    ssize_t n = read(STDIN_FILENO, chunk, sizeof(chunk));
    if (n < 0) {
        if (errno != EINTR)
            perror("read");
        return;
    }
    if (n == 0) { 
        running = 0;
        return;
    }

    for (ssize_t i = 0; i < n; i++) {
        if (chunk[i] == '\n') {
            line[len] = '\0';
            len = 0;

            if (line[0] == '\0')
                continue;

            if (send_message(sock, MSG_TEXT, line) < 0)
                perror("send_message");
        } else if (len < sizeof(line) - 1) {
            line[len++] = chunk[i]; 
        }
    }
}

int main(void)
{
    long my_id = getpid();

    int sock = create_socket();
    if (sock < 0)
        return EXIT_FAILURE;

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    
    if (send_message(sock, MSG_JOIN, NULL) < 0)
    {
        perror("send_message(JOIN)");
        exit(-1);
    }

    struct pollfd fds[2];
    fds[0].fd = STDIN_FILENO;
    fds[0].events = POLLIN;
    fds[1].fd = sock;
    fds[1].events = POLLIN;

    while (running) {
        int ret = poll(fds, 2, -1);
        if (ret < 0) {
            if (errno == EINTR)
                continue; /* сигнал: running уже сброшен, цикл завершится */
            perror("poll");
            break;
        }

        if (fds[0].revents & (POLLIN))
            handle_stdin(sock);

        if (fds[1].revents & POLLIN)
            handle_incoming(sock, my_id);
    }

    if (send_message(sock, MSG_LEAVE, NULL) < 0)
        perror("send_message(LEAVE)");

    close(sock);
    return EXIT_SUCCESS;
}