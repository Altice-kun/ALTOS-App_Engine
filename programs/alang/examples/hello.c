#include "altos_app_runtime.h"

ALTOS_APP_MAIN {
    static const char message[] = "C\n";
    char copy[sizeof message];
    memcpy(copy, message, sizeof copy);
    return altos_app_write(copy, sizeof copy - 1) < 0;
}
