#include "altos_app_runtime.h"
#include <stdio.h>

int putchar(int ch) {
    unsigned char byte = (unsigned char)ch;
    return altos_app_write(&byte, 1) == 1 ? byte : EOF;
}

int puts(const char *s) {
    size_t n = 0;
    while (s[n]) ++n;
    if (altos_app_write(s, n) < 0 || putchar('\n') == EOF) return EOF;
    return 0;
}
