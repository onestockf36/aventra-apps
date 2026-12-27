#ifndef HINDSIGHT_DLFCN_H
#define HINDSIGHT_DLFCN_H
#define RTLD_NOW 0x0002
#define RTLD_GLOBAL 0x0100
void *dlopen(const char *, int);
void *dlsym(void *, const char *);
int dlclose(void *);
char *dlerror(void);
#endif
