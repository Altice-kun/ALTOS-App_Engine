#include "../native/syscall.h"

static volatile unsigned ran;

__attribute__((noreturn)) void _start(void) {
    static const char start[]="Hello from the ALTOS App Engine.\n";
    static const char resumed[]="Application resumed after waiting.\n";
    ran=1;
    altos_user_call(ALTOS_USER_WRITE,(uintptr_t)start,sizeof(start)-1);
    int64_t waited=altos_user_call(ALTOS_USER_SLEEP_TICKS,25,0);
    if (!waited && ran==1) altos_user_call(ALTOS_USER_WRITE,(uintptr_t)resumed,sizeof(resumed)-1);
    altos_user_call(ALTOS_USER_EXIT,waited||ran!=1,0);
    for (;;) __asm__ volatile("pause");
}
