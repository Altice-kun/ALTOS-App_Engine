#include "altos_app_runtime.h"
/* SysV x86-64 C calling convention permits the unused argument registers for
 * main(void). main(int,char**) receives an empty argument list instead of
 * uninitialized register values. No environment is provided. */
extern int altos_main(int argc, char **argv) __asm__("main");
ALTOS_APP_MAIN {
    char *argv[] = {0};
    return altos_main(0, argv);
}
