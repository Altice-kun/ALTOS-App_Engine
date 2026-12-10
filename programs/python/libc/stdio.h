#ifndef ALTOS_MICROPY_STDIO_H
#define ALTOS_MICROPY_STDIO_H
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#include <stddef.h>
int printf(const char *,...);
int putchar(int);
#endif
