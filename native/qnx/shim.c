#include <stdio.h>
#include <string.h>
#include <unistd.h>

int hindsight_vfprintf(FILE *f, const char *format, va_list ap)
{
    char text[256];
    int n = vsnprintf(text, sizeof text, format, ap);
    (void)f;
    if (n < 0) return n;
    if (n >= (int)sizeof text) n = (int)sizeof text - 1;
    return (int)write(2, text, (size_t)n);
}

int hindsight_fprintf(FILE *f, const char *format, ...)
{
    va_list ap;
    int n;
    va_start(ap, format);
    n = hindsight_vfprintf(f, format, ap);
    va_end(ap);
    return n;
}

int hindsight_fputc(int c, FILE *f)
{
    const char byte = (char)c;
    (void)f;
    return write(2, &byte, 1) == 1 ? c : -1;
}
