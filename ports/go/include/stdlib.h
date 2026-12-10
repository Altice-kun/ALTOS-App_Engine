#ifndef ALTOS_SM_STDLIB_H
#define ALTOS_SM_STDLIB_H
#include <stddef.h>
void* malloc(size_t);
void* calloc(size_t, size_t);
void* realloc(void*, size_t);
void free(void*);
__attribute__((noreturn)) void abort(void);
#endif
