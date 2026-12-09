
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
typedef struct {uint64_t native_process,native_deadline;uint32_t native_owner;} kernel_task_t;
typedef struct {uint64_t rax,rdi;} interrupt_frame_t;
typedef struct {uint32_t id;} account_user_t;
static account_user_t user={1};
static uint64_t timer_ticks;
static unsigned allocations;
static void kernel_preempt_enter(void){}
static void kernel_preempt_leave(void){}
static const account_user_t* accounts_current(void){return &user;}
static void* kmalloc(size_t n){void* p=malloc(n);if(p)allocations++;return p;}
static void kfree(void* p){if(p){assert(allocations);allocations--;free(p);}}
static int process_copy(uint64_t id,uint32_t owner,uint64_t addr,void* dst,unsigned n,int out){
    (void)id;(void)owner;
    if(!addr)return -1;
    if(out)memcpy((void*)(uintptr_t)addr,dst,n);else memcpy(dst,(void*)(uintptr_t)addr,n);
    return 0;
}
#include "../kernel/native_game.h"
static uint32_t frame[NATIVE_GAME_WIDTH*NATIVE_GAME_HEIGHT];
int main(void){
    kernel_task_t task={1,0,1};
    interrupt_frame_t call={ALTOS_GAME_PRESENT,(uintptr_t)frame};
    native_game_grant(1,1);assert(!allocations);
    task.native_process=2;assert(native_game_call(&task,&call)==ALTOS_USER_EACCES);assert(!allocations);
    task.native_process=1;
    frame[0]=0xff112233;
    assert(!native_game_call(&task,&call)&&allocations==2&&native_game.front[0]==0x112233);
    uint64_t rev=native_game.revision;
    timer_ticks=1;assert(native_game_call(&task,&call)==ALTOS_USER_EAGAIN);
    timer_ticks=2;assert(!native_game_call(&task,&call)&&native_game.revision==rev);
    timer_ticks=4;call.rdi=0;assert(native_game_call(&task,&call)==ALTOS_USER_EFAULT);
    assert(native_game.revision==rev&&native_game.front[0]==0x112233);
    frame[0]=0x334455;call.rdi=(uintptr_t)frame;
    assert(!native_game_call(&task,&call)&&native_game.revision==rev+1&&native_game.front[0]==0x334455);
    native_game_event((altos_widget_event_t){.type=ALTOS_WIDGET_KEY,.value='a'});
    altos_widget_event_t event={0};call=(interrupt_frame_t){ALTOS_GAME_POLL,(uintptr_t)&event};
    assert(native_game_call(&task,&call)==1&&event.value=='a');
    native_game_release();assert(!allocations&&!native_game.front&&!native_game.staging&&!native_game.active);
    puts("PASS: lazy frame allocation, unchanged frame suppression, atomic failure, ownership and release");
    return 0;
}

