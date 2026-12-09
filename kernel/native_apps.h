#ifndef ALTOS_NATIVE_APPS_H
#define ALTOS_NATIVE_APPS_H

#include "../include/altos_app_package.h"

static struct {
    uint64_t process, task, revision;
    uint32_t owner;
    unsigned length;
    int exit_code;
    char title[ALTOS_APP_TITLE_BYTES], status[128], output[2048];
} native_app;

static void native_app_status(const char* status) {
    content_copy(native_app.status,status,sizeof(native_app.status));
    native_app.revision++;
}

static int native_app_file(const char* path) {
    return document_suffix(path,"ALT")||document_suffix(path,"ELF");
}

#ifndef ALTOS_MEMORY_HOST_TEST
#include "../build/programs/hello_alt.generated.h"

static void native_app_output(uint64_t process, const char* text, unsigned count) {
    if (native_app.process!=process || !native_app.task) return;
    unsigned free_bytes=sizeof(native_app.output)-1-native_app.length;
    if (count>free_bytes) count=free_bytes;
    if (!count) return;
    memcpy(native_app.output+native_app.length,text,count);
    native_app.length+=count;
    native_app.output[native_app.length]=0;
    native_app.revision++;
}

static void native_app_stop(void) {
    if (!native_app.task) return;
    native_game_release();
    task_cancel(native_app.task);
    task_reap(native_app.task);
    native_app.process=native_app.task=0;
    native_app.exit_code=-1;
    native_app_status("Application stopped");
}

static void native_app_poll(void) {
    if (!native_app.task) return;
    const account_user_t* user=accounts_current();
    if (!user || user->id!=native_app.owner) {
        native_app_stop();
        native_app.output[0]=native_app.title[0]=native_app.status[0]=0;
        native_app.length=0;
        return;
    }
    int slot=task_slot_by_id(native_app.task);
    if (slot>=0 && kernel_tasks[slot].state!=TASK_ZOMBIE) return;
    int exit_code=slot<0 ? -1 : kernel_tasks[slot].exit_status;
    native_game_release();
    if (slot>=0) task_reap(native_app.task);
    native_app.process=native_app.task=0;
    native_app.exit_code=exit_code;
    native_app_status(exit_code==NATIVE_USER_TIMEOUT?"Time limit reached":
                      exit_code==NATIVE_USER_FAULT?"Application fault contained":"Application finished");
    serial_print("[ALTOS App] ");serial_print(native_app.status);serial_print(".\r\n");
}

static int native_app_launch_elf(const uint8_t* elf,unsigned length,const char* title) {
    const account_user_t* user=accounts_current();
    if (!user) {native_app_status("Sign in to run an application");return -1;}
    native_app_poll();
    if (native_app.task) {native_app_status("Stop the running application first");return -1;}
    kernel_preempt_enter();
    uint64_t process=process_load_elf(user->id,elf,length),task=0;
    int result=-1;
    if (process) {
        if (native_spawn(process,user->id,0,0,30*ALTOS_USER_TIMER_HZ,&task))
            process_destroy(process,user->id);
        else {
            native_app.process=process;native_app.task=task;native_app.owner=user->id;
            native_game_grant(process,user->id);
            native_app.length=0;native_app.output[0]=0;native_app.exit_code=0;
            content_copy(native_app.title,title,sizeof(native_app.title));
            native_app_status("Application running");
            serial_print("[ALTOS App] Application started.\r\n");
            result=0;
        }
    }
    if (result) native_app_status(process?"Could not create application task":process_error);
    kernel_preempt_leave();
    return result;
}

static int native_app_launch_package(const uint8_t* bytes,unsigned length) {
    altos_app_package package;
    if (altos_app_parse(bytes,length,&package)) {
        native_app_status("Invalid ALT application package");
        return -1;
    }
    return native_app_launch_elf(package.elf,package.elf_size,package.title);
}

static int native_app_demo(void) {
    return native_app_launch_package(builtin_alt_package,sizeof(builtin_alt_package));
}

static int native_app_open(const char* path) {
    if (!session_system_allowed()) {native_app_status("Owner or administrator rank required");return -1;}
    native_app_poll();
    if (native_app.task) {native_app_status("Stop the running application first");return -1;}
    if (!native_app_file(path)) {native_app_status("Choose an .ALT or .ELF application");return -1;}
    int raw_elf=document_suffix(path,"ELF");
    unsigned capacity=ALTOS_APP_MAX_ELF+(raw_elf?0:ALTOS_APP_HEADER_BYTES);

    /* Authorize and load the same bytes while the shared scratch buffer is owned. */
    kernel_preempt_enter();
    if (!desktop_preferences_loaded) desktop_prefs_load();
    if (!security.ready) security_init();
    int result=-1;
    char full[FS_PATH_MAX];
    uint32_t length;
    if (fs_mount()||fs_normalize(path,full)||
        fs_read_file(full,security_file_buffer,capacity,&length))
        native_app_status("Application unavailable or too large");
    else if (security_authorize_loaded(full,security_file_buffer,length)) native_app_status(security.status);
    else if (raw_elf) {
        const char* name=full;
        for(const char* p=full;*p;p++)if(*p=='/')name=p+1;
        result=native_app_launch_elf(security_file_buffer,length,name);
    } else result=native_app_launch_package(security_file_buffer,length);
    kernel_preempt_leave();
    return result;
}
#else
static void native_app_stop(void) {}
static void native_app_poll(void) {}
static int native_app_demo(void) {native_app_status("Native execution is tested in QEMU");return -1;}
static int native_app_open(const char* path) {(void)path;return native_app_demo();}
#endif

static void native_app_reset(void) {
    native_app_stop();
    uint64_t revision=native_app.revision+1;
    memset(&native_app,0,sizeof(native_app));
    native_app.revision=revision;
}

#endif
