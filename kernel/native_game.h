#ifndef ALTOS_NATIVE_GAME_H
#define ALTOS_NATIVE_GAME_H
#include "../include/altos_user_abi.h"
#include "../include/altos_user_widget.h"
/* One isolated canvas for the signed-in launcher-owned application. */
enum { NATIVE_GAME_WIDTH=160, NATIVE_GAME_HEIGHT=120, NATIVE_GAME_EVENTS=32,
       ALTOS_GAME_PRESENT=83, ALTOS_GAME_POLL=84 };
#define NATIVE_GAME_FRAME_BYTES (NATIVE_GAME_WIDTH*NATIVE_GAME_HEIGHT*sizeof(uint32_t))
static struct {
    uint64_t process, revision, last_frame;
    uint32_t owner;
    unsigned active, head, count;
    uint32_t* front;
    uint32_t* staging;
    altos_widget_event_t events[NATIVE_GAME_EVENTS];
} native_game;
static void native_game_release(void) {
    kernel_preempt_enter();
    native_game.process=0;native_game.owner=0;native_game.active=0;
    if(native_game.front)kfree(native_game.front);
    if(native_game.staging)kfree(native_game.staging);
    native_game.front=native_game.staging=NULL;
    native_game.head=native_game.count=0;native_game.revision++;
    kernel_preempt_leave();
}
static void native_game_grant(uint64_t process,uint32_t owner) {
    native_game_release();native_game.process=process;native_game.owner=owner;
}
static void native_game_event(altos_widget_event_t event) {
    if(!native_game.active)return;
    kernel_preempt_enter();
    if(native_game.count==NATIVE_GAME_EVENTS){
        native_game.head=(native_game.head+1)%NATIVE_GAME_EVENTS;native_game.count--;
    }
    native_game.events[(native_game.head+native_game.count)%NATIVE_GAME_EVENTS]=event;
    native_game.count++;
    kernel_preempt_leave();
}
#ifndef ALTOS_MEMORY_HOST_TEST
static int64_t native_game_call(kernel_task_t* task,interrupt_frame_t* frame) {
    uint64_t id=task->native_process;
    uint32_t owner=task->native_owner;
    const account_user_t* user=accounts_current();
    if(!id||id!=native_game.process||owner!=native_game.owner||!user||user->id!=owner)
        return ALTOS_USER_EACCES;
    if(frame->rax==ALTOS_GAME_PRESENT){
        /* Rate limit to 50 frames/s. Failed copies never change the displayed frame. */
        if(native_game.active&&timer_ticks-native_game.last_frame<2)return ALTOS_USER_EAGAIN;
        if(!native_game.front){
            uint32_t* front=kmalloc(NATIVE_GAME_FRAME_BYTES);
            uint32_t* staging=kmalloc(NATIVE_GAME_FRAME_BYTES);
            if(!front||!staging){if(front)kfree(front);if(staging)kfree(staging);return ALTOS_USER_ENOMEM;}
            native_game.front=front;native_game.staging=staging;
        }
        if(process_copy(id,owner,frame->rdi,native_game.staging,NATIVE_GAME_FRAME_BYTES,0))
            return ALTOS_USER_EFAULT;
        unsigned changed=!native_game.active;
        for(unsigned i=0;i<NATIVE_GAME_WIDTH*NATIVE_GAME_HEIGHT;i++){
            native_game.staging[i]&=0xFFFFFF;
            if(!changed&&native_game.staging[i]!=native_game.front[i])changed=1;
        }
        if(changed){
            uint32_t* old=native_game.front;
            native_game.front=native_game.staging;native_game.staging=old;
            native_game.revision++;
        }
        if(!native_game.active){
            /* Do not renew indefinitely: one bounded interactive session. */
            task->native_deadline=timer_ticks+30u*60u*ALTOS_USER_TIMER_HZ;
            native_game.active=1;
        }
        native_game.last_frame=timer_ticks;
        return 0;
    }
    if(!native_game.active||!native_game.count)return ALTOS_USER_EAGAIN;
    if(process_copy(id,owner,frame->rdi,&native_game.events[native_game.head],
                    sizeof(altos_widget_event_t),1))return ALTOS_USER_EFAULT;
    native_game.head=(native_game.head+1)%NATIVE_GAME_EVENTS;native_game.count--;
    return 1;
}
#endif
#endif
