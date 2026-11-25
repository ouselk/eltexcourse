#include <string.h>
#include <arpa/inet.h>

#include "proto.h"

static uint32_t get32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return ntohl(v);
}

static void put32(uint8_t *p, uint32_t v)
{
    v = htonl(v);
    memcpy(p, &v, sizeof(v));
}

void parser_init(struct parser *p)
{
    memset(p, 0, sizeof(*p));
}

int parser_feed(struct parser *p, const uint8_t *buf, size_t n, size_t *used)
{
    size_t pos = 0;

    while (pos < n) {
        if (p->hdr_got < HEADER_LEN) {
            /* накапливаем заголовок */
            size_t need = HEADER_LEN - p->hdr_got;
            size_t take = (n - pos < need) ? n - pos : need;

            memcpy(p->hdr + p->hdr_got, buf + pos, take);
            p->hdr_got += take;
            pos += take;
            if (p->hdr_got < HEADER_LEN)
                break;

            p->f.type      = p->hdr[0];
            p->f.sender_id = get32(p->hdr + 1);
            p->f.len       = get32(p->hdr + 5);
            p->pay_got     = 0;

            if (p->f.type > MSG_FILE || p->f.len > MAX_PAYLOAD) {
                *used = pos;
                return -1;
            }
        } else {
            /* накапливаем payload */
            size_t need = p->f.len - p->pay_got;
            size_t take = (n - pos < need) ? n - pos : need;

            memcpy(p->f.payload + p->pay_got, buf + pos, take);
            p->pay_got += take;
            pos += take;
        }

        if (p->hdr_got == HEADER_LEN && p->pay_got == p->f.len) {
            p->f.payload[p->f.len] = '\0';
            p->hdr_got = 0;          /* следующий вызов начнёт новый кадр */
            *used = pos;
            return 1;
        }
    }

    *used = pos;
    return 0;
}

size_t frame_encode(uint8_t *out, uint8_t type, uint32_t sender_id,
                    const void *payload, uint32_t len)
{
    out[0] = type;
    put32(out + 1, sender_id);
    put32(out + 5, len);
    if (len > 0)
        memcpy(out + HEADER_LEN, payload, len);
    return HEADER_LEN + len;
}

int file_payload_encode(uint8_t *out, const char *name,
                        const void *data, size_t size)
{
    size_t nl = strlen(name);

    if (nl == 0 || nl > MAX_FILENAME_LEN || size > MAX_FILE_SIZE)
        return -1;

    out[0] = (uint8_t)nl;
    memcpy(out + 1, name, nl);
    if (size > 0)
        memcpy(out + 1 + nl, data, size);
    return (int)(1 + nl + size);
}

int file_payload_decode(const struct frame *f, char *name, size_t name_cap,
                        const uint8_t **data, size_t *size)
{
    if (f->len < 1)
        return -1;

    size_t nl = f->payload[0];
    if (nl == 0 || 1 + nl > f->len || name_cap < nl + 1)
        return -1;

    size_t sz = f->len - 1 - nl;
    if (sz > MAX_FILE_SIZE)
        return -1;

    memcpy(name, f->payload + 1, nl);
    name[nl] = '\0';
    *data = f->payload + 1 + nl;
    *size = sz;
    return 0;
}