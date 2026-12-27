/* The few declarations the camera worker needs from QNX 6.5 libc. FILE stays opaque. */
#ifndef HINDSIGHT_STDIO_H
#define HINDSIGHT_STDIO_H
#include <stdarg.h>
#include <stddef.h>
typedef struct hindsight_file FILE;
FILE *fopen(const char *, const char *);
int fclose(FILE *);
size_t fread(void *, size_t, size_t, FILE *);
size_t fwrite(const void *, size_t, size_t, FILE *);
int rename(const char *, const char *);
int snprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
int vsnprintf(char *, size_t, const char *, va_list);
/* stderr is a data object with an SDK-defined layout, so diagnostics go straight to descriptor 2. */
#define stderr ((FILE *)0)
#define fprintf hindsight_fprintf
#define vfprintf hindsight_vfprintf
#define fputc hindsight_fputc
int hindsight_fprintf(FILE *, const char *, ...) __attribute__((format(printf, 2, 3)));
int hindsight_vfprintf(FILE *, const char *, va_list);
int hindsight_fputc(int, FILE *);
#endif
