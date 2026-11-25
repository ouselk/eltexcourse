#ifndef PROTO_H
#define PROTO_H

#include <stddef.h>
#include <stdint.h>

/* Типы сообщений */
#define MSG_JOIN   0   /* шлёт только сервер: клиент подключился */
#define MSG_TEXT   1   /* текст */
#define MSG_LEAVE  2   /* шлёт только сервер: клиент отключился */
#define MSG_FILE   3   /* файл целиком (имя + данные), влезает в один кадр */

#define MAX_TEXT_LEN      512
#define MAX_FILE_SIZE     4096          /* лимит размера файла, байт */
#define MAX_FILENAME_LEN  255

/* payload файла: [1 байт: длина имени][имя][данные] */
#define MAX_PAYLOAD       (1 + MAX_FILENAME_LEN + MAX_FILE_SIZE)

/* Заголовок кадра: type(1) + sender_id(4) + len(4), числа в сетевом порядке */
#define HEADER_LEN        9
#define MAX_FRAME_LEN     (HEADER_LEN + MAX_PAYLOAD)

struct frame {
    uint8_t  type;
    uint32_t sender_id;
    uint32_t len;
    uint8_t  payload[MAX_PAYLOAD + 1];   /* +1: после данных всегда стоит '\0' */
};

/* Состояние разбора входящего потока (по одному на каждое соединение) */
struct parser {
    uint8_t      hdr[HEADER_LEN];
    size_t       hdr_got;     /* сколько байт заголовка накоплено */
    size_t       pay_got;     /* сколько байт payload накоплено */
    struct frame f;           /* текущий (или только что готовый) кадр */
};

void parser_init(struct parser *p);

/* Скармливает парсеру n байт из buf.
 * *used  - сколько байт потреблено (при готовом кадре может быть < n:
 *          вызывающий обязан продолжить с buf + *used).
 * Возвращает: 1 - кадр готов (лежит в p->f до следующего вызова),
 *             0 - нужны ещё данные,
 *            -1 - ошибка протокола (неизвестный тип или len > MAX_PAYLOAD). */
int parser_feed(struct parser *p, const uint8_t *buf, size_t n, size_t *used);

/* Собирает кадр в out (размер не меньше HEADER_LEN + len).
 * Возвращает полный размер кадра. payload может быть NULL при len == 0. */
size_t frame_encode(uint8_t *out, uint8_t type, uint32_t sender_id,
                    const void *payload, uint32_t len);

/* Формирует payload для MSG_FILE. Возвращает его длину или -1
 * (пустое/слишком длинное имя, размер больше MAX_FILE_SIZE). */
int file_payload_encode(uint8_t *out, const char *name,
                        const void *data, size_t size);

/* Разбирает payload MSG_FILE. name получает имя с '\0' (name_cap >= MAX_FILENAME_LEN + 1).
 * Возвращает 0 или -1, если payload битый или данные больше MAX_FILE_SIZE. */
int file_payload_decode(const struct frame *f, char *name, size_t name_cap,
                        const uint8_t **data, size_t *size);

#endif /* PROTO_H */