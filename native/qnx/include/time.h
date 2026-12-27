#ifndef HINDSIGHT_TIME_H
#define HINDSIGHT_TIME_H
struct timespec { unsigned tv_sec; long tv_nsec; };
int nanosleep(const struct timespec *, struct timespec *);
#endif
