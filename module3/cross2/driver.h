#ifndef DRIVER_H
#define DRIVER_H

#include <stddef.h>
#include <sys/types.h>

// Создает процесс driver, связанный с родителем через socketpair.
// Родитель: возвращает pid, в *parent_fd кладет свой конец сокета (при ошибке -1).
// Ребенок: закрывает fds_to_close и stdin и уходит в цикл driver, назад не возвращается.
pid_t driver_spawn(int *parent_fd, const int *fds_to_close, size_t n);
typedef struct {
    int64_t busy_until_ms;
} driver_state_t;

#endif