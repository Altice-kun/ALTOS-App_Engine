#include "../include/altos_app_package.h"

__declspec(dllexport) int test_altos_app_parse(const uint8_t* bytes, unsigned length,
                                             altos_app_package* package) {
    return altos_app_parse(bytes, length, package);
}
