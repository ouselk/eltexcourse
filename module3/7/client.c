#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <poll.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/socket.h>
 
#include "net.h"
#include "proto.h"
 
#define DOWNLOAD_DIR "downloads"
 
static volatile sig_atomic_t running = 1;
static struct parser parser;
static char save_dir[64];       /* downloads/<pid>: у каждого клиента своя папка */
 
static void on_signal(int sig)
{
    (void)sig;
    running = 0;
}
 
static int send_frame(int sock, uint8_t type, const void *payload, uint32_t len)
{
    uint8_t buf[MAX_FRAME_LEN];
    size_t n = frame_encode(buf, type, 0, payload, len);  /* id подставит сервер */
 
    if (send_all(sock, buf, n) < 0) {
        perror("send");
        running = 0;
        return -1;
    }
    return 0;
}
 
static int write_all(int fd, const uint8_t *buf, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, buf, len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        buf += n;
        len -= (size_t)n;
    }
    return 0;
}
 
/* ---------- приём ---------- */
 
static void save_file(uint32_t sender, const char *raw_name,
                      const uint8_t *data, size_t size)
{
    /* оставляем только последний компонент пути, чтобы "../../x" не вышло из папки */
    const char *name = raw_name;
    const char *s;
    while ((s = strpbrk(name, "/\\")) != NULL)
        name = s + 1;
    if (*name == '\0' || strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        name = "file";
 
    mkdir(DOWNLOAD_DIR, 0755);
    mkdir(save_dir, 0755);
 
    char path[512];
    int fd = -1;
 
    /* не перезаписываем существующие файлы: name, name.1, name.2, ... */
    for (int i = 0; i < 1000; i++) {
        if (i == 0)
            snprintf(path, sizeof(path), "%s/%s", save_dir, name);
        else
            snprintf(path, sizeof(path), "%s/%s.%d", save_dir, name, i);
 
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd >= 0 || errno != EEXIST)
            break;
    }
    if (fd < 0) {
        perror("open");
        return;
    }
 
    if (write_all(fd, data, size) < 0)
        perror("write");
    close(fd);
 
    printf("[*] %u прислал файл, сохранён как %s (%zu байт)\n", sender, path, size);
}
 
static void handle_frame(const struct frame *f)
{
    switch (f->type) {
    case MSG_JOIN:
        printf("[*] %u присоединился к чату\n", f->sender_id);
        break;
    case MSG_LEAVE:
        printf("[*] %u покинул чат\n", f->sender_id);
        break;
    case MSG_TEXT:
        printf("[%u]: %s\n", f->sender_id, f->payload);
        break;
    case MSG_FILE: {
        char name[MAX_FILENAME_LEN + 1];
        const uint8_t *data;
        size_t size;
 
        if (file_payload_decode(f, name, sizeof(name), &data, &size) < 0)
            fprintf(stderr, "[!] получен битый файл от %u\n", f->sender_id);
        else
            save_file(f->sender_id, name, data, size);
        break;
    }
    }
}
 
static void handle_incoming(int sock)
{
    uint8_t buf[4096];
    ssize_t n = recv(sock, buf, sizeof(buf), 0);
 
    if (n == 0) {
        printf("[*] Соединение с сервером закрыто\n");
        running = 0;
        return;
    }
    if (n < 0) {
        if (errno != EINTR) {
            perror("recv");
            running = 0;
        }
        return;
    }
 
    size_t off = 0;
    while (off < (size_t)n) {
        size_t used;
        int r = parser_feed(&parser, buf + off, (size_t)n - off, &used);
        off += used;
 
        if (r < 0) {
            fprintf(stderr, "[!] ошибка протокола, отключаюсь\n");
            running = 0;
            return;
        }
        if (r == 1)
            handle_frame(&parser.f);
    }
    fflush(stdout);
}
 
/* ---------- отправка ---------- */
 
/* Простой вариант: читаем файл целиком (он <= MAX_FILE_SIZE) и шлём одним кадром. */
static void send_file(int sock, const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        perror(path);
        return;
    }
 
    static uint8_t data[MAX_FILE_SIZE + 1];
    size_t size = fread(data, 1, sizeof(data), fp);
    int err = ferror(fp);
    fclose(fp);
 
    if (err) {
        fprintf(stderr, "[!] не удалось прочитать %s\n", path);
        return;
    }
    if (size > MAX_FILE_SIZE) {
        fprintf(stderr, "[!] файл больше %d байт, не отправляю\n", MAX_FILE_SIZE);
        return;
    }
 
    const char *name = strrchr(path, '/');
    name = (name != NULL) ? name + 1 : path;
 
    static uint8_t payload[MAX_PAYLOAD];
    int plen = file_payload_encode(payload, name, data, size);
    if (plen < 0) {
        fprintf(stderr, "[!] некорректное имя файла\n");
        return;
    }
 
    if (send_frame(sock, MSG_FILE, payload, (uint32_t)plen) == 0)
        printf("[*] файл %s отправлен (%zu байт)\n", name, size);
}
 
static void process_line(int sock, const char *line)
{
    if (strcmp(line, "/quit") == 0) {
        running = 0;
        return;
    }
 
    if (strncmp(line, "/file", 5) == 0 && (line[5] == ' ' || line[5] == '\0')) {
        const char *p = line + 5;
        while (*p == ' ')
            p++;
        if (*p == '\0')
            fprintf(stderr, "[!] использование: /file <путь>\n");
        else
            send_file(sock, p);
        return;
    }
 
    send_frame(sock, MSG_TEXT, line, (uint32_t)strlen(line));
}
 
static void handle_stdin(int sock)
{
    static char line[MAX_TEXT_LEN + 1];
    static size_t len = 0;
    char chunk[256];
 
    ssize_t n = read(STDIN_FILENO, chunk, sizeof(chunk));
    if (n < 0) {
        if (errno != EINTR)
            perror("read");
        return;
    }
    if (n == 0) {           /* EOF на stdin */
        running = 0;
        return;
    }
 
    for (ssize_t i = 0; i < n && running; i++) {
        if (chunk[i] == '\n') {
            line[len] = '\0';
            len = 0;
 
            if (line[0] != '\0')
                process_line(sock, line);
        } else if (len < sizeof(line) - 1) {
            line[len++] = chunk[i];
        }
    }
    fflush(stdout);
}
 
int main(void)
{
    snprintf(save_dir, sizeof(save_dir), "%s/%ld", DOWNLOAD_DIR, (long)getpid());
 
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;          /* без SA_RESTART: poll вернёт EINTR */
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
 
    int sock = net_connect();
    if (sock < 0)
        return EXIT_FAILURE;
 
    parser_init(&parser);
    printf("Подключено к %s:%d. Команды: /file <путь>, /quit\n",
           SERVER_ADDR, SERVER_PORT);
    fflush(stdout);
 
    struct pollfd fds[2];
    fds[0].fd = STDIN_FILENO;
    fds[0].events = POLLIN;
    fds[1].fd = sock;
    fds[1].events = POLLIN;
 
    while (running) {
        int ret = poll(fds, 2, -1);
        if (ret < 0) {
            if (errno == EINTR)
                continue;           /* сигнал: running уже сброшен */
            perror("poll");
            break;
        }
 
        if (fds[0].revents & (POLLIN | POLLHUP))
            handle_stdin(sock);
 
        if (running && (fds[1].revents & (POLLIN | POLLHUP | POLLERR)))
            handle_incoming(sock);
    }
 
    /* LEAVE клиент не шлёт: сервер увидит закрытие соединения сам */
    close(sock);
    return EXIT_SUCCESS;
}
 