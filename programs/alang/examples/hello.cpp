#include "altos_app_runtime.h"

extern "C" int64_t twice(int64_t value);

ALTOS_APP_MAIN {
    constexpr int64_t expected = 42;
    if (twice(21) != expected) return 1;
    static const char message[] = "C++ and Alang linked\n";
    altos_app_write(message, sizeof message - 1);
    return 0;
}
