#ifndef HINDSIGHT_SIGNAL_H
#define HINDSIGHT_SIGNAL_H
#define SIGTERM 15
typedef int sig_atomic_t;
void (*signal(int, void (*)(int)))(int);
#endif
