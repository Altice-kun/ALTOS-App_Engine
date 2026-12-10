#include "../../include/altos_app_runtime.h"
#include "py/compile.h"
#include "py/gc.h"
#include "py/lexer.h"
#include "py/mpprint.h"
#include "py/runtime.h"
#include "py/stackctrl.h"
#include <string.h>

#define SCRIPT_LIMIT 8192u
#define STACK_TOP (ALTOS_USER_VIRTUAL_BASE+UINT64_C(0x40000000))
static unsigned char heap[96*1024] __attribute__((aligned(16)));
static char source[SCRIPT_LIMIT];
static const char default_name[]="/MAIN.PY";
extern const unsigned char altos_python_script[];
extern const size_t altos_python_script_size;

#define note(s) ((void)altos_app_write((s),sizeof(s)-1))

void mp_hal_stdout_tx_strn_cooked(const char *text,size_t len){
    if(altos_app_write(text,len)<0)altos_app_exit(7);
}
/* x86-64 SysV callers preserve these registers. Spill them without binding
 * C variables to RBP (Clang may reserve it as its live frame pointer). The
 * downward-growing stack above this aligned array is mapped by ALTOS. */
__attribute__((noinline)) void gc_collect(void){
    uintptr_t spill[6];
    __asm__ volatile("movq %%rbx,%0; movq %%rbp,%1; movq %%r12,%2; "
                     "movq %%r13,%3; movq %%r14,%4; movq %%r15,%5"
                     : "=m"(spill[0]),"=m"(spill[1]),"=m"(spill[2]),
                       "=m"(spill[3]),"=m"(spill[4]),"=m"(spill[5]) : : "memory");
    gc_collect_start();
    gc_collect_root((void **)spill,(STACK_TOP-(uintptr_t)spill)/sizeof(uintptr_t));
    gc_collect_end();
}
_Noreturn void nlr_jump_fail(void *value){
    (void)value;note("MicroPython: fatal interpreter error.\n");altos_app_exit(8);
}
_Noreturn void abort(void){nlr_jump_fail(NULL);}

static int execute_script(const char *text,size_t bytes){
    nlr_buf_t nlr;
    if(nlr_push(&nlr)==0){
        mp_lexer_t *lexer=mp_lexer_new_from_str_len(MP_QSTR_MAIN_dot_PY,text,bytes,0);
        qstr name=lexer->source_name;
        mp_parse_tree_t tree=mp_parse(lexer,MP_PARSE_FILE_INPUT);
        mp_obj_t fun=mp_compile(&tree,name,false);
        mp_call_function_0(fun);
        nlr_pop();
        return 0;
    }
    mp_obj_print_exception(&mp_plat_print,MP_OBJ_FROM_PTR(nlr.ret_val));
    return 1;
}

static int read_profile_source(size_t *bytes) {
    char path[64];
    int64_t count=altos_user_call(ALTOS_USER_PROFILE_HOME,(uintptr_t)path,sizeof(path)-sizeof(default_name));
    if(count<0||count>(int64_t)(sizeof(path)-sizeof(default_name))){
        note("MicroPython: cannot locate the active ALTOS profile.\n");return 2;
    }
    memcpy(path+count,default_name,sizeof(default_name));
    int64_t fd=altos_user_call(ALTOS_USER_OPEN_RO,(uintptr_t)path,(uint64_t)count+sizeof(default_name)-1);
    if(fd<0){note("MicroPython: place MAIN.PY in your ALTOS user folder.\n");return 3;}
    int64_t size=altos_user_call(ALTOS_USER_FILE_SIZE,fd,0);
    if(size<=0||size>SCRIPT_LIMIT){
        altos_user_call(ALTOS_USER_CLOSE,fd,0);
        note("MicroPython: MAIN.PY must be 1 to 8192 bytes.\n");return 4;
    }
    uint64_t done=0;
    while(done<(uint64_t)size){
        uint64_t part=(uint64_t)size-done;
        if(part>ALTOS_USER_PAGE_SIZE)part=ALTOS_USER_PAGE_SIZE;
        int64_t n=altos_user_call4(ALTOS_USER_PREAD,fd,(uintptr_t)(source+done),part,done);
        if(n<=0||n>size-(int64_t)done)break;
        done+=(uint64_t)n;
    }
    altos_user_call(ALTOS_USER_CLOSE,fd,0);
    if(done!=(uint64_t)size||memchr(source,0,done)){
        note("MicroPython: MAIN.PY is unreadable or contains a NUL byte.\n");return 5;
    }
    *bytes=(size_t)size;
    return 0;
}
ALTOS_APP_MAIN {
    size_t bytes=altos_python_script_size;
    const char *text=(const char *)altos_python_script;
    if(!bytes){
        int error=read_profile_source(&bytes);
        if(error)return error;
        text=source;
    }
    if(altos_user_call(ALTOS_USER_CAP_ENTER,0,0)<0){
        note("MicroPython: could not restrict script capabilities.\n");return 6;
    }
    note("MicroPython v1.26.1 / ALTOS\n");
    /* ALTOS maps eight stack pages immediately below its user window end. */
    mp_stack_set_top((void *)(uintptr_t)STACK_TOP);
    mp_stack_set_limit(24*1024);
    gc_init(heap,heap+sizeof(heap));
    mp_init();
    int status=execute_script(text,bytes);
    mp_deinit();
    return status;
}
