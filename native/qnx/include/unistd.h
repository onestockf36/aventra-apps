#ifndef HINDSIGHT_UNISTD_H
#define HINDSIGHT_UNISTD_H
#include <stddef.h>
typedef int ssize_t;
ssize_t write(int, const void *, size_t);
int unlink(const char *);
unsigned alarm(unsigned);
void _exit(int) __attribute__((noreturn));
#endif
