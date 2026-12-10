#ifndef ALTOS_SM_SETJMP_H
#define ALTOS_SM_SETJMP_H
/* The WABT public header declares an optional trap recovery buffer. This
 * executable exits its process on traps; no setjmp/longjmp call is linked. */
typedef unsigned long jmp_buf[8];
int setjmp(jmp_buf);
__attribute__((noreturn)) void longjmp(jmp_buf, int);
#endif
