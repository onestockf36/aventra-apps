/* Stands in for QNX's libc.so.3 when the ARM worker runs under qemu-arm: checks what the entry code passes to
 * _init_libc and implements the 8-byte QNX mutex. Every other function comes from the ARM Linux libc. */
#define _POSIX_C_SOURCE 200809L
#include <sched.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { uint32_t count, owner; } qnx_mutex_t;

static void stop(const char *why)
{
    if (write(2, why, strlen(why)) < 0) _exit(98);
    _exit(97);
}

void _init_libc(int argc, char **argv, char **envp, uint32_t *auxv, void (*cleanup)(void))
{
    char **p = envp;
    if (argc < 1 || argv[argc] || envp != argv + argc + 1 || !cleanup) stop("bad _init_libc arguments\n");
    while (*p) ++p;
    if ((void *)auxv != (void *)(p + 1)) stop("bad auxiliary vector\n");
    if ((uintptr_t)__builtin_dwarf_cfa() & 7u) stop("bad stack\n");   /* sp at the call */
}

int pthread_mutex_lock(qnx_mutex_t *m)
{
    for (;;) {
        uint32_t free_static = 0xffffffffu, free_used = 0;
        if (__atomic_compare_exchange_n(&m->owner, &free_static, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)
            || __atomic_compare_exchange_n(&m->owner, &free_used, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return 0;
        sched_yield();
    }
}

int pthread_mutex_unlock(qnx_mutex_t *m)
{
    if (m->owner != 1) stop("unlocked a free mutex\n");
    __atomic_store_n(&m->owner, 0, __ATOMIC_RELEASE);
    return 0;
}
