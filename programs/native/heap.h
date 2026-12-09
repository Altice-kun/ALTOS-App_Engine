#ifndef ALTOS_NATIVE_HEAP_H
#define ALTOS_NATIVE_HEAP_H

#include <stddef.h>

void* malloc(size_t size);
void* calloc(size_t count, size_t size);
void* realloc(void* pointer, size_t size);
void free(void* pointer);

#endif
