#ifndef ALTOS_APP_RUNTIME_H
#define ALTOS_APP_RUNTIME_H

#include <stddef.h>
#include "../programs/native/syscall.h"

#ifdef __cplusplus
#define ALTOS_APP_EXTERN_C extern "C"
#else
#define ALTOS_APP_EXTERN_C extern
#endif

ALTOS_APP_EXTERN_C void* memcpy(void* destination, const void* source, size_t count);
ALTOS_APP_EXTERN_C void* memmove(void* destination, const void* source, size_t count);
ALTOS_APP_EXTERN_C void* memset(void* destination, int value, size_t count);
ALTOS_APP_EXTERN_C int memcmp(const void* left, const void* right, size_t count);

static inline int64_t altos_app_write(const void* bytes, uint64_t length) {
    if (!length) return 0;
    if (!bytes || length > INT64_MAX) return ALTOS_USER_EINVAL;
    const uint8_t* data = (const uint8_t*)bytes;
    for (uint64_t offset = 0; offset < length;) {
        uint64_t count = length - offset;
        if (count > ALTOS_USER_WRITE_MAX) count = ALTOS_USER_WRITE_MAX;
        int64_t result = altos_user_call(ALTOS_USER_WRITE, (uintptr_t)(data + offset), count);
        if (result != (int64_t)count) return result < 0 ? result : ALTOS_USER_EIO;
        offset += count;
    }
    return (int64_t)length;
}

static inline int64_t altos_app_wait(uint64_t ticks) {
    return altos_user_call(ALTOS_USER_SLEEP_TICKS, ticks, 0);
}

__attribute__((noreturn)) static inline void altos_app_exit(int32_t code) {
    altos_user_call(ALTOS_USER_EXIT, (uint32_t)code, 0);
    for (;;) __asm__ volatile("pause");
}

/* Use once in an application. The volatile state provides a writable segment
 * for the static ALTOS linker layout even when the app uses only literals. */
#define ALTOS_APP_MAIN \
    static int32_t altos_app_main(void); \
    ALTOS_APP_EXTERN_C __attribute__((noreturn)) void _start(void) { \
        static volatile uint8_t started; \
        started = 1; \
        altos_app_exit(altos_app_main()); \
    } \
    static int32_t altos_app_main(void)

#endif
