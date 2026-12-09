/* A bounded, foreground-only software surface; no framebuffer is mapped
 * into ring 3. This is an ALTOS platform probe, not a Gecko widget yet. */
#ifndef ALTOS_NATIVE_WIDGET_H
#define ALTOS_NATIVE_WIDGET_H
#include "../include/altos_user_widget.h"

enum { WIDGET_X=32, WIDGET_Y=64, WIDGET_WIDTH=128, WIDGET_HEIGHT=96 };
static struct {
    uint64_t process;
    uint32_t owner;
    int pending;
    altos_widget_event_t event;
    uint32_t pixels[ALTOS_WIDGET_MAX_PIXELS];
    uint32_t saved[WIDGET_WIDTH*WIDGET_HEIGHT];
} native_widget;

static int64_t native_widget_call(kernel_task_t* task,interrupt_frame_t* frame) {
    uint64_t id=task->native_process;
    uint32_t owner=task->native_owner;
    const account_user_t* user=accounts_current();
    if(!id||id!=native_widget.process||owner!=native_widget.owner||!user||user->id!=owner)
        return ALTOS_USER_EACCES;
    if(frame->rax==ALTOS_USER_WIDGET_INFO){
        const altos_widget_info_t info={WIDGET_WIDTH,WIDGET_HEIGHT,ALTOS_WIDGET_PIXEL_XRGB8888,ALTOS_WIDGET_MAX_PIXELS};
        return process_copy(id,owner,frame->rdi,(void*)&info,sizeof(info),1)?ALTOS_USER_EFAULT:0;
    }
    if(frame->rax==ALTOS_USER_WIDGET_BLIT){
        altos_widget_rect_t r;
        if(process_copy(id,owner,frame->rdi,&r,sizeof(r),0))return ALTOS_USER_EFAULT;
        if(!r.width||!r.height||r.x>=WIDGET_WIDTH||r.y>=WIDGET_HEIGHT||
           r.width>WIDGET_WIDTH-r.x||r.height>WIDGET_HEIGHT-r.y||
           r.height>ALTOS_WIDGET_MAX_PIXELS/r.width)return ALTOS_USER_EINVAL;
        unsigned size=r.width*r.height*sizeof(uint32_t);
        if(process_copy(id,owner,frame->rsi,native_widget.pixels,size,0))return ALTOS_USER_EFAULT;
        for(unsigned i=0;i<r.width*r.height;i++)native_widget.pixels[i]&=0xFFFFFF;
        gfx_surface_t source={native_widget.pixels,r.width,r.height,r.width,1,size};
        gfx_context_t destination=screen_context;
        gfx_set_clip(&destination,(gfx_rect_t){WIDGET_X,WIDGET_Y,WIDGET_WIDTH,WIDGET_HEIGHT});
        gfx_blit(&destination,WIDGET_X+r.x,WIDGET_Y+r.y,&source,0,0,r.width,r.height);
        return 0;
    }
    if(!native_widget.pending){
        input_event_t event;
        for(unsigned budget=0;budget<INPUT_QUEUE_SIZE;budget++){
            if(!input_poll_event(&event))break;
            if(event.type==INPUT_KEY){
                native_widget.event=(altos_widget_event_t){.type=ALTOS_WIDGET_KEY,.value=(int32_t)event.key};
            }else if(event.type==INPUT_POINTER||event.type==INPUT_WHEEL){
                if(event.x<WIDGET_X||event.x>=WIDGET_X+WIDGET_WIDTH||
                   event.y<WIDGET_Y||event.y>=WIDGET_Y+WIDGET_HEIGHT)continue;
                native_widget.event=(altos_widget_event_t){
                    .type=event.type==INPUT_POINTER?ALTOS_WIDGET_POINTER:ALTOS_WIDGET_WHEEL,
                    .buttons=event.buttons,.x=event.x-WIDGET_X,.y=event.y-WIDGET_Y,
                    .value=event.type==INPUT_WHEEL?(int32_t)event.key:0};
            }else continue;
            native_widget.pending=1;
            break;
        }
    }
    if(!native_widget.pending)return ALTOS_USER_EAGAIN;
    if(process_copy(id,owner,frame->rdi,&native_widget.event,sizeof(native_widget.event),1))return ALTOS_USER_EFAULT;
    native_widget.pending=0;
    return 1;
}

static int native_widget_preview(uint32_t owner);
#endif
