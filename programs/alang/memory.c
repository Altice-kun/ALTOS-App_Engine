#include <stddef.h>
#include <stdint.h>

#define FALLBACK(name) __attribute__((weak, section(".text." #name)))

FALLBACK(memcpy) void* memcpy(void* destination, const void* source, size_t count) {
    unsigned char* d = destination;
    const unsigned char* s = source;
    for (size_t i = 0; i < count; i++) d[i] = s[i];
    return destination;
}

FALLBACK(memmove) void* memmove(void* destination, const void* source, size_t count) {
    unsigned char* d = destination;
    const unsigned char* s = source;
    if ((uintptr_t)d < (uintptr_t)s) {
        for (size_t i = 0; i < count; i++) d[i] = s[i];
    } else {
        for (size_t i = count; i > 0; i--) d[i - 1] = s[i - 1];
    }
    return destination;
}

FALLBACK(memset) void* memset(void* destination, int value, size_t count) {
    unsigned char* d = destination;
    for (size_t i = 0; i < count; i++) d[i] = (unsigned char)value;
    return destination;
}

FALLBACK(memcmp) int memcmp(const void* left, const void* right, size_t count) {
    const unsigned char* a = left;
    const unsigned char* b = right;
    for (size_t i = 0; i < count; i++) {
        if (a[i] != b[i]) return (int)a[i] - (int)b[i];
    }
    return 0;
}
