#include "heap.h"
#include "syscall.h"

/* Each allocation has a consecutive anonymous page range. The kernel owns
 * zeroing and mapping protection. The header preserves SysV's 16-byte
 * alignment and leaves the allocation's page count available to free(). */
typedef struct {
    size_t size;
    size_t pages;
} heap_header_t;

_Static_assert(sizeof(heap_header_t) == 16, "ALTOS x86-64 heap alignment");

void* malloc(size_t size) {
    if (!size) size = 1;
    if (size > SIZE_MAX - sizeof(heap_header_t)) return NULL;
    size_t pages = (size + sizeof(heap_header_t) - 1) / ALTOS_USER_PAGE_SIZE + 1;
    int64_t memory = altos_user_call(ALTOS_USER_MAP_ANON, pages, 0);
    if (memory <= 0) return NULL;
    heap_header_t* allocation = (heap_header_t*)(uintptr_t)memory;
    allocation->size = size;
    allocation->pages = pages;
    return allocation + 1;
}

void* calloc(size_t count, size_t size) {
    if (count && size > SIZE_MAX / count) return NULL;
    return malloc(count * size);
}

void free(void* pointer) {
    if (!pointer) return;
    heap_header_t* allocation = (heap_header_t*)pointer - 1;
    altos_user_call(ALTOS_USER_UNMAP_ANON, (uintptr_t)allocation, allocation->pages);
}

void* realloc(void* pointer, size_t size) {
    if (!pointer) return malloc(size);
    if (!size) {
        free(pointer);
        return NULL;
    }
    heap_header_t* allocation = (heap_header_t*)pointer - 1;
    size_t capacity = allocation->pages * ALTOS_USER_PAGE_SIZE - sizeof(*allocation);
    if (size <= capacity) {
        allocation->size = size;
        return pointer;
    }
    unsigned char* next = malloc(size);
    if (!next) return NULL;
    const unsigned char* previous = pointer;
    for (size_t i = 0; i < allocation->size; i++) next[i] = previous[i];
    free(pointer);
    return next;
}
