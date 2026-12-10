#ifndef ALTOS_MICROPY_CONFIG_H
#define ALTOS_MICROPY_CONFIG_H
#include <stdint.h>
#include <stddef.h>
typedef intptr_t mp_int_t;
typedef uintptr_t mp_uint_t;
typedef long mp_off_t;
#define alloca __builtin_alloca
#define MICROPY_MPHALPORT_H "mphalport.h"
#define MICROPY_CONFIG_ROM_LEVEL MICROPY_CONFIG_ROM_LEVEL_MINIMUM
#define MICROPY_ENABLE_COMPILER (1)
#define MICROPY_ENABLE_EXTERNAL_IMPORT (0)
#define MICROPY_ENABLE_GC (1)
#define MICROPY_PY_GC (1)
#define MICROPY_STACK_CHECK (1)
#define MICROPY_USE_INTERNAL_ERRNO (1)
#define MICROPY_LONGINT_IMPL MICROPY_LONGINT_IMPL_MPZ
#define MICROPY_PY_BUILTINS_SET (1)
#define MICROPY_PY_BUILTINS_ENUMERATE (1)
#define MICROPY_PY_BUILTINS_BYTEARRAY (1)
#define MICROPY_PY_BUILTINS_PROPERTY (1)
#define MICROPY_FLOAT_IMPL MICROPY_FLOAT_IMPL_NONE
#endif
