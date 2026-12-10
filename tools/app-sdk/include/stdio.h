#ifndef ALTOS_APP_STDIO_H
#define ALTOS_APP_STDIO_H
#ifdef __cplusplus
extern "C" {
#endif
#define EOF (-1)
int puts(const char *text);
int putchar(int value);
#ifdef __cplusplus
}
#endif
#endif
