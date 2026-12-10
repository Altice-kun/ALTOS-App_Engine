#ifndef ALTOS_SM_ASSERT_H
#define ALTOS_SM_ASSERT_H
__attribute__((noreturn)) void sm_assert_fail(void);
#define assert(condition) ((condition) ? (void)0 : sm_assert_fail())
#endif
