#ifndef ALTOS_NATIVE_SYSCALL_H
#define ALTOS_NATIVE_SYSCALL_H

#include "../../include/altos_user_abi.h"

static inline int64_t altos_user_call4(unsigned number, uint64_t first, uint64_t second,
                                       uint64_t third, uint64_t fourth) {
    register uint64_t result __asm__("rax") = number;
    register uint64_t argument4 __asm__("r10") = fourth;
    __asm__ volatile("int $%c5" : "+a"(result)
                     : "D"(first), "S"(second), "d"(third), "r"(argument4),
                       "i"(ALTOS_USER_INTERRUPT) : "memory", "cc");
    return (int64_t)result;
}

static inline int64_t altos_user_call(unsigned number, uint64_t first, uint64_t second) {
    return altos_user_call4(number, first, second, 0, 0);
}

/* Initial workers are joinable, with an implicit process deadline. This
 * bring-up wrapper sleeps between polls; it is not a futex/condvar backend. */
static inline int64_t altos_user_thread_join(uint64_t thread) {
    for (;;) {
        int64_t result=altos_user_call(ALTOS_USER_THREAD_TRY_JOIN,thread,0);
        if(result!=ALTOS_USER_EAGAIN)return result;
        result=altos_user_call(ALTOS_USER_SLEEP_TICKS,1,0);
        if(result<0)return result;
    }
}
#endif
