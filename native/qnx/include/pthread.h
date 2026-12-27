/* Sizes and the static initializer match the workers built with the QNX SDK. */
#ifndef HINDSIGHT_PTHREAD_H
#define HINDSIGHT_PTHREAD_H
typedef int pthread_t;
typedef struct { int count; unsigned owner; } pthread_mutex_t;
#define PTHREAD_MUTEX_INITIALIZER { (int)0x80000000u, 0xffffffffu }
int pthread_create(pthread_t *, const void *, void *(*)(void *), void *);
int pthread_join(pthread_t, void **);
int pthread_mutex_lock(pthread_mutex_t *);
int pthread_mutex_unlock(pthread_mutex_t *);
#endif
