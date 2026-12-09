#ifndef ALTOS_NATIVE_EXECUTION_H
#define ALTOS_NATIVE_EXECUTION_H

#include "native_game.h"
#ifndef ALTOS_MEMORY_HOST_TEST
#include "../include/altos_user_abi.h"
#include "../build/programs/native_probe.generated.h"
#include "../build/programs/nspr_probe.generated.h"
#include "../build/programs/gecko_probe.generated.h"
#include "native_widget.h"

#ifdef ALTOS_ENABLE_SPIDERMONKEY
#include "../include/altos_spidermonkey.h"

static struct {
    uint64_t process,task;
    unsigned length,truncated;
    char output[4096];
} spidermonkey_terminal;

static void native_spidermonkey_output(const char* text,unsigned count) {
    unsigned available=sizeof(spidermonkey_terminal.output)-1-spidermonkey_terminal.length;
    if(count>available){count=available;spidermonkey_terminal.truncated=1;}
    memcpy(spidermonkey_terminal.output+spidermonkey_terminal.length,text,count);
    spidermonkey_terminal.length+=count;
    spidermonkey_terminal.output[spidermonkey_terminal.length]=0;
}
#endif

static void native_app_output(uint64_t process, const char* text, unsigned count);

enum {NATIVE_USER_FAULT=-100, NATIVE_USER_TIMEOUT=-101};
enum { NATIVE_FS_BASE = 0xC0000100u, NATIVE_GS_BASE = 0xC0000101u };
static struct {uint64_t cr4,fs,gs;} native_saved_cpu;

static uint64_t native_read_msr(uint32_t address){
    uint32_t low,high;
    __asm__ volatile("rdmsr" : "=a"(low),"=d"(high) : "c"(address));
    return ((uint64_t)high<<32)|low;
}
static void native_write_msr(uint32_t address,uint64_t value){
    __asm__ volatile("wrmsr" :: "c"(address),"a"((uint32_t)value),"d"((uint32_t)(value>>32)) : "memory");
}
/* Called with interrupts masked by the scheduler. The task and dispatcher
 * stacks are supervisor mappings present in every process page-table root. */
static void native_task_switch(kernel_task_t* previous,const kernel_task_t* next){
    if(previous==next || (!previous->native_process&&!next->native_process))return;
    if(previous->native_process) previous->native_fs_base = native_read_msr(NATIVE_FS_BASE);
    if(next->native_process){
        process_space_t* space=process_find(next->native_process,next->native_owner);
        if(!space)kernel_panic("Native task has no prepared address space.");
        if(!previous->native_process){
            native_saved_cpu.cr4=vmm_read_cr4();
            native_saved_cpu.fs=native_read_msr(NATIVE_FS_BASE);
            native_saved_cpu.gs=native_read_msr(NATIVE_GS_BASE);
            /* FXSAVE owns x87/SSE2 only. Disable user FSGSBASE and AVX. */
            uint64_t cr4=native_saved_cpu.cr4&~((UINT64_C(1)<<16)|(UINT64_C(1)<<18));
            __asm__ volatile("movq %0,%%cr4" :: "r"(cr4) : "memory");
        }
        native_write_msr(NATIVE_FS_BASE,next->native_fs_base);
        native_write_msr(NATIVE_GS_BASE,0);
        uint64_t* private_root=vmm_table(space->root);
        const uint64_t* kernel_root=vmm_table(vmm_root);
        for(unsigned i=0;i<512;i++)if(i!=1)private_root[i]=kernel_root[i]&~UINT64_C(4);
        vmm_activate(space->root);
    }else{
        vmm_activate(vmm_root);
        __asm__ volatile("movw %0,%%ds; movw %0,%%es" :: "a"((uint16_t)KERNEL_DATA_SELECTOR) : "memory");
        native_write_msr(NATIVE_FS_BASE,native_saved_cpu.fs);
        native_write_msr(NATIVE_GS_BASE,native_saved_cpu.gs);
        __asm__ volatile("movq %0,%%cr4" :: "r"(native_saved_cpu.cr4) : "memory");
    }
}

/* Bounded, fixed-size stack aperture. Every worker has an unmapped guard
 * on either side; the main stack and anonymous heap use other ranges. */
#define NATIVE_WORKER_STACK_BASE (PROCESS_USER_END-UINT64_C(0x200000))
#define NATIVE_WORKER_STACK_STRIDE ((ALTOS_USER_THREAD_STACK_MAX_PAGES+2u)*PAGE_SIZE)
#define NATIVE_WORKER_LIMIT 4u

static int64_t native_thread_create(kernel_task_t* parent,uint64_t entry,uint64_t arg,uint64_t fs,uint64_t stack_bytes);

/* IRQs masked on the unmap path. Clear registrations before the same
 * virtual address can be reused for an unrelated synchronization word. */
static void native_futex_invalidate(const process_space_t* space,uint64_t start,uint64_t size) {
    for(unsigned i=2;i<TASK_MAX;i++){
        kernel_task_t* waiter=&kernel_tasks[i];
        uint64_t address=waiter->native_futex_address;
        if(waiter->state==TASK_SLEEPING&&waiter->native_process==space->id&&
           waiter->native_owner==space->owner&&address>=start&&address-start<size){
            waiter->context->rax=(uint64_t)ALTOS_USER_EFAULT;
            waiter->native_futex_address=0;
            waiter->state=TASK_READY;
        }
    }
}

static void native_worker_stack_release(process_space_t* space,uint64_t base,unsigned pages){
    uint64_t flags=irq_save_disable();
    native_futex_invalidate(space,base,pages*PAGE_SIZE);
    irq_restore(flags);
    for(unsigned i=0;i<pages;i++){
        process_page_t* page=process_page(space,base+(uint64_t)i*PAGE_SIZE);
        if(!page||!(page->protection&PROCESS_THREAD_STACK))
            kernel_panic("Native worker stack metadata is inconsistent.");
        if(pmm_free_page(process_detach_page(space,page)))
            kernel_panic("Native worker stack frame could not be freed.");
    }
}

static void native_task_release(kernel_task_t* task){
    if(!task->native_process)return;
    process_space_t* space=process_find(task->native_process,task->native_owner);
    if(!space||!space->native_workers)
        kernel_panic("Native task address-space reference is missing.");
    if(task->native_worker_stack){
        native_worker_stack_release(space,task->native_worker_stack,task->native_worker_stack_pages);
    }else if(space->native_workers>1){
        /* Only the launcher reaps the initial task. When it does, no worker
         * may survive it (including external stop and unjoined exit). */
        for(unsigned i=2;i<TASK_MAX;i++){
            kernel_task_t* peer=&kernel_tasks[i];
            if(peer!=task&&peer->native_process==space->id&&peer->native_owner==space->owner){
                if(task_cancel(peer->id)||task_reap(peer->id))
                    kernel_panic("Native process worker cleanup failed.");
            }
        }
    }
    if(--space->native_workers){
        task->native_process=0;
        return;
    }
    native_tcp_release(task->native_process,task->native_owner);
    native_dns_release(task->native_process,task->native_owner);
    native_files_release(task->native_process, task->native_owner);
    if(process_destroy(task->native_process,task->native_owner))
        kernel_panic("Native task address-space cleanup failed.");
    task->native_process=0;
}

static interrupt_frame_t* native_task_finish(interrupt_frame_t* frame,int result){
    if(task_mark_exited(result))kernel_panic(task_error);
    return task_schedule(frame,0);
}

/* EXIT and fatal exceptions kill the group. Preserve the initial task
 * record for the launcher, and leave actual reaping to that launcher on
 * another supervisor stack. IRQs are masked by the user interrupt gate. */
static interrupt_frame_t* native_process_finish(interrupt_frame_t* frame,kernel_task_t* task,int result){
    for(unsigned i=2;i<TASK_MAX;i++){
        kernel_task_t* peer=&kernel_tasks[i];
        if(peer==task||peer->native_process!=task->native_process||peer->native_owner!=task->native_owner)continue;
        if(task_cancel(peer->id))kernel_panic("Native group termination failed.");
        if(!peer->native_worker_stack)peer->exit_status=result;
    }
    return native_task_finish(frame,result);
}

static kernel_task_t* native_join_peer(const kernel_task_t* self,uint64_t id){
    int slot=task_slot_by_id(id);
    if(slot<2)return NULL;
    kernel_task_t* target=&kernel_tasks[slot];
    if(target->native_process!=self->native_process||target->native_owner!=self->native_owner||
       !target->native_worker_stack||target->native_detached)return NULL;
    return target;
}

static int64_t native_thread_try_join(const kernel_task_t* self,uint64_t id){
    const kernel_task_t* target=native_join_peer(self,id);
    if(!target)return ALTOS_USER_ENOENT;
    if(target==self)return ALTOS_USER_EINVAL;
    if(target->state!=TASK_ZOMBIE)return ALTOS_USER_EAGAIN;
    uint32_t status=(uint32_t)target->exit_status;
    return task_reap(id)?ALTOS_USER_EBUSY:(int64_t)status;
}

static int64_t native_thread_detach(kernel_task_t* self,uint64_t id){
    kernel_task_t* target=native_join_peer(self,id);
    if(!target)return ALTOS_USER_ENOENT;
    if(target->waiter_slot>=0)return ALTOS_USER_EBUSY;
    if(target->state==TASK_ZOMBIE)return task_reap(id)?ALTOS_USER_EBUSY:0;
    target->native_detached=1;
    return 0;
}

static interrupt_frame_t* native_thread_wait(kernel_task_t* self,interrupt_frame_t* frame){
    uint64_t id=frame->rdi;
    kernel_task_t* target=native_join_peer(self,id);
    if(!target){frame->rax=(uint64_t)ALTOS_USER_ENOENT;return frame;}
    for(unsigned i=0;i<TASK_MAX&&target;i++){
        if(target==self){frame->rax=(uint64_t)ALTOS_USER_EINVAL;return frame;}
        target=native_join_peer(self,target->native_join_target);
    }
    if(native_join_peer(self,id)->state==TASK_ZOMBIE){frame->rax=0;return frame;}
    frame->rax=(uint64_t)ALTOS_USER_ETIMEDOUT;
    if((int64_t)(timer_ticks-self->native_deadline)>=0)return frame;
    self->wake_tick=self->native_deadline;
    self->native_join_target=id;
    self->state=TASK_SLEEPING;
    return task_schedule(frame,0);
}

static int64_t native_tcp_call(kernel_task_t* task,const interrupt_frame_t* frame) {
    uint64_t process=task->native_process;
    uint32_t owner=task->native_owner;
    const account_user_t* user=accounts_current();
    if(!user||user->id!=owner)return ALTOS_USER_EACCES;
    if(frame->rax==ALTOS_USER_TCP_CONNECT) {
        uint32_t sequence;
        if(frame->rdi>UINT32_MAX||frame->rsi>UINT16_MAX)return ALTOS_USER_EINVAL;
        if(accounts_random((uint8_t*)&sequence,sizeof(sequence)))return ALTOS_USER_EIO;
        return native_tcp_connect(process,owner,(uint32_t)frame->rdi,(uint16_t)frame->rsi,sequence);
    }
    native_tcp_stream_t* stream=native_tcp_lookup(process,owner,frame->rdi);
    if(!stream)return ALTOS_USER_EBADF;
    if(frame->rax==ALTOS_USER_TCP_CLOSE){native_tcp_drop(stream,1);return 0;}
    if(stream->state==TCP_ERROR)return stream->error;
    int error=native_tcp_network_error(stream);
    if(error)return error;
    int writable=stream->state==TCP_OPEN&&!stream->tx_size&&stream->peer_window;
    if(frame->rax==ALTOS_USER_TCP_POLL) {
        unsigned flags=stream->state==TCP_OPEN?ALTOS_USER_TCP_CONNECTED:0;
        if(stream->rx_size||stream->peer_fin)flags|=ALTOS_USER_TCP_READABLE;
        if(writable)flags|=ALTOS_USER_TCP_WRITABLE;
        if(stream->peer_fin)flags|=ALTOS_USER_TCP_HANGUP;
        return flags;
    }
    if(!frame->rdx)return 0;
    unsigned bytes=frame->rdx>ALTOS_USER_TCP_IO_MAX?ALTOS_USER_TCP_IO_MAX:(unsigned)frame->rdx;
    if(frame->rax==ALTOS_USER_TCP_SEND) {
        if(!writable)return ALTOS_USER_EAGAIN;
        if(bytes>stream->mss)bytes=stream->mss;
        if(bytes>stream->peer_window)bytes=stream->peer_window;
        if(process_copy(process,owner,frame->rsi,stream->transmit,bytes,0))return ALTOS_USER_EFAULT;
        stream->tx_size=bytes;
        stream->retries=0;
        stream->retry_due=timer_ticks;
        stream->queue_due=timer_ticks+NATIVE_TCP_CONNECT_TICKS;
        return bytes;
    }
    if(!stream->rx_size)return stream->peer_fin?0:ALTOS_USER_EAGAIN;
    if(bytes>stream->rx_size)bytes=stream->rx_size;
    uint8_t buffer[ALTOS_USER_TCP_IO_MAX];
    for(unsigned i=0;i<bytes;i++)buffer[i]=stream->receive[(stream->rx_head+i)%NATIVE_TCP_RX_CAPACITY];
    if(process_copy(process,owner,frame->rsi,buffer,bytes,1))return ALTOS_USER_EFAULT;
    if(frame->rax==ALTOS_USER_TCP_PEEK)return bytes;
    stream->rx_head=(stream->rx_head+bytes)%NATIVE_TCP_RX_CAPACITY;
    stream->rx_size-=bytes;
    stream->ack_pending=1;
    return bytes;
}

static int64_t native_dns_call(const kernel_task_t* task,const interrupt_frame_t* frame) {
    uint64_t process=task->native_process;
    uint32_t owner=task->native_owner;
    const account_user_t* user=accounts_current();
    if(!user||user->id!=owner)return ALTOS_USER_EACCES;
    if(frame->rax==ALTOS_USER_DNS_BEGIN) {
        char name[ALTOS_USER_DNS_NAME_MAX];
        if(!frame->rsi||frame->rsi>sizeof(name))return ALTOS_USER_EINVAL;
        unsigned length=(unsigned)frame->rsi;
        if(process_copy(process,owner,frame->rdi,name,length,0))return ALTOS_USER_EFAULT;
        return native_dns_begin(process,owner,name,length);
    }
    if(!native_dns.id||frame->rdi!=native_dns.id||process!=native_dns.process||owner!=native_dns.owner)
        return ALTOS_USER_EBADF;
    if(!frame->rsi){native_dns_release(process,owner);return 0;}
    int status=native_dns.status;
    if(status==ALTOS_USER_EAGAIN)return status;
    if(!status&&process_copy(process,owner,frame->rsi,&native_dns.result,sizeof(native_dns.result),1))
        return ALTOS_USER_EFAULT;
    native_dns_release(process,owner);
    return status;
}

/* The interrupt gate keeps the scheduler from changing either inbox during
 * validation, copying, and committing a single message. */
static kernel_task_t* native_ipc_target(uint64_t id,uint32_t owner){
    kernel_task_t* live=NULL;
    for(unsigned slot=2;slot<TASK_MAX;slot++){
        kernel_task_t* task=&kernel_tasks[slot];
        if(task->native_process!=id||task->native_owner!=owner||task->state<TASK_READY||
           task->state==TASK_ZOMBIE||task->stop_requested)continue;
        if(!live)live=task;
        if(task->state==TASK_SLEEPING&&task->native_ipc_waiting&&
           (int64_t)(timer_ticks-task->wake_tick)<0)return task;
    }
    return live;
}

static int64_t native_ipc_call(const kernel_task_t* task,const interrupt_frame_t* frame){
    uint64_t id=task->native_process;
    uint32_t owner=task->native_owner;
    const account_user_t* user=accounts_current();
    process_space_t* sender=process_find(id,owner);
    if(!user||user->id!=owner||!sender)return ALTOS_USER_EACCES;

    const int send_page=frame->rax==ALTOS_USER_IPC_SEND_PAGE;
    if(frame->rax==ALTOS_USER_IPC_SEND||send_page){
        if(sender->capability_mode)return ALTOS_USER_EACCES;
        if(!frame->rdi||!frame->rdx||frame->rdx>(send_page?PAGE_SIZE:PROCESS_MESSAGE_BYTES))return ALTOS_USER_EINVAL;
        process_space_t* receiver=process_find(frame->rdi,owner);
        kernel_task_t* target=native_ipc_target(frame->rdi,owner);
        if(!receiver||!target)return ALTOS_USER_EACCES;
        if(receiver->messages==PROCESS_MESSAGES)return ALTOS_USER_EAGAIN;
        unsigned length=(unsigned)frame->rdx;
        if(send_page){
            uint64_t physical=pmm_alloc_page();
            if(!physical)return ALTOS_USER_ENOMEM;
            void* snapshot=vmm_table(physical);
            memset(snapshot,0,PAGE_SIZE);
            if(process_copy(id,owner,frame->rsi,snapshot,length,0)){
                pmm_free_page(physical);
                return ALTOS_USER_EFAULT;
            }
            process_message_t* message=&receiver->message[receiver->messages++];
            *message=(process_message_t){.info={.sender=id,.length=length},.page=physical};
        }else{
            uint8_t bytes[PROCESS_MESSAGE_BYTES];
            if(process_copy(id,owner,frame->rsi,bytes,length,0))return ALTOS_USER_EFAULT;
            if(process_send(id,frame->rdi,owner,bytes,length))return ALTOS_USER_EIO;
        }
        if(target->state==TASK_SLEEPING&&target->native_ipc_waiting&&
           (int64_t)(timer_ticks-target->wake_tick)<0){
            /* Only wake a published IPC wait, not an ordinary sleep. */
            target->context->rax=1;
            target->native_ipc_waiting=0;
            target->state=TASK_READY;
        }
        return (int64_t)length;
    }

    if(!sender->messages)return ALTOS_USER_EAGAIN;
    process_message_t* message=&sender->message[0];
    if(!!message->page!=(frame->rax==ALTOS_USER_IPC_RECV_PAGE))return ALTOS_USER_ENOMSG;
    uint64_t mapped=0;
    if(message->page){
        mapped=process_map_snapshot(sender,message->page);
        if(!mapped)return ALTOS_USER_ENOMEM;
    }
    if(process_copy(id,owner,frame->rdi,&message->info,sizeof(message->info),1)){
        if(mapped)process_detach_page(sender,process_page(sender,mapped));
        return ALTOS_USER_EFAULT;
    }
    int64_t result=mapped?(int64_t)mapped:(int64_t)message->info.length;
    process_pop_message(sender); /* Snapshot ownership has moved from FIFO to mapping. */
    return result;
}

/* ALTOS currently schedules user threads on one CPU. With this interrupt
 * gate masked, no user store or other futex call can interleave the atomic
 * comparison with parking. An SMP implementation must take a shared lock. */
static int64_t native_futex_call(kernel_task_t* self,interrupt_frame_t* frame,int* park) {
    const uint64_t address=frame->rdi, now=timer_ticks;
    if(address&3)return ALTOS_USER_EINVAL;
    process_space_t* space=process_find(self->native_process,self->native_owner);
    const process_page_t* page=space?process_page(space,address):NULL;
    if(!page||!(page->protection&PROCESS_WRITE))return ALTOS_USER_EFAULT;
    if(frame->rax==ALTOS_USER_FUTEX_WAIT){
        if(frame->rsi>UINT32_MAX||frame->r10)return ALTOS_USER_EINVAL;
        const uint8_t* physical=(const uint8_t*)vmm_table(page->physical);
        const uint32_t* word=(const uint32_t*)(physical+(address&(PAGE_SIZE-1)));
        if(__atomic_load_n(word,__ATOMIC_RELAXED)!=(uint32_t)frame->rsi)return ALTOS_USER_EAGAIN;
        if(!frame->rdx||(int64_t)(self->native_deadline-now)<=0)return ALTOS_USER_ETIMEDOUT;
        uint64_t remaining=self->native_deadline-now;
        self->wake_tick=now+(frame->rdx<remaining?frame->rdx:remaining);
        self->native_futex_address=address;
        self->state=TASK_SLEEPING;
        *park=1;
        /* The timer leaves this result in place; a signal overrides it. */
        return ALTOS_USER_ETIMEDOUT;
    }
    uint64_t woken=0;
    for(unsigned i=2;i<TASK_MAX&&woken<frame->rsi;i++){
        kernel_task_t* peer=&kernel_tasks[i];
        if(peer->state!=TASK_SLEEPING||peer->native_process!=space->id||
           peer->native_owner!=space->owner||peer->native_futex_address!=address||
           (int64_t)(now-peer->wake_tick)>=0)continue;
        peer->native_futex_address=0;
        peer->context->rax=0;
        peer->state=TASK_READY;
        woken++;
    }
    return (int64_t)woken;
}

static interrupt_frame_t* native_interrupt_dispatch(interrupt_frame_t* frame){
    kernel_task_t* task=&kernel_tasks[task_current_slot];
    if(task_current_slot<2||!task->native_process)
        kernel_panic("Unexpected user-mode interrupt context.");
    if(frame->vector==32){
        if(task->stop_requested||(int64_t)(timer_ticks-task->native_deadline)>=0)
            return native_process_finish(frame,task,NATIVE_USER_TIMEOUT);
        return task_schedule(frame,1);
    }
    if(frame->vector<32){
        serial_print("[ALTOS User ABI] User exception contained.\r\n");
        return native_process_finish(frame,task,NATIVE_USER_FAULT);
    }
    switch(frame->rax){
    case ALTOS_USER_EXIT: return native_process_finish(frame,task,(int)(uint32_t)frame->rdi);
    case ALTOS_USER_THREAD_CREATE:
        frame->rax=frame->r10?(uint64_t)ALTOS_USER_EINVAL:
            (uint64_t)native_thread_create(task,frame->rdi,frame->rsi,frame->rdx,0);
        break;
    case ALTOS_USER_THREAD_CREATE_SIZED:
        frame->rax=(uint64_t)native_thread_create(task,frame->rdi,frame->rsi,frame->rdx,frame->r10);
        break;
    case ALTOS_USER_THREAD_EXIT:
        if(task->native_worker_stack)return native_task_finish(frame,(int)(uint32_t)frame->rdi);
        frame->rax=(uint64_t)ALTOS_USER_EINVAL;
        break;
    case ALTOS_USER_THREAD_TRY_JOIN:
        frame->rax=(uint64_t)native_thread_try_join(task,frame->rdi);
        break;
    case ALTOS_USER_THREAD_ID: frame->rax=task->id;break;
    case ALTOS_USER_THREAD_DETACH: frame->rax=(uint64_t)native_thread_detach(task,frame->rdi);break;
    case ALTOS_USER_THREAD_WAIT: return native_thread_wait(task,frame);
    case ALTOS_USER_TLS_GET:
        frame->rax=frame->rdi<ALTOS_USER_TLS_KEYS?task->native_tls[frame->rdi]:(uint64_t)ALTOS_USER_EINVAL;
        break;
    case ALTOS_USER_TLS_SET:
        if(frame->rdi>=ALTOS_USER_TLS_KEYS)frame->rax=(uint64_t)ALTOS_USER_EINVAL;
        else {task->native_tls[frame->rdi]=frame->rsi;frame->rax=0;}
        break;
    case ALTOS_USER_FUTEX_WAIT: case ALTOS_USER_FUTEX_WAKE: {
        int park=0;
        frame->rax=(uint64_t)native_futex_call(task,frame,&park);
        if(park)return task_schedule(frame,0);
        break;
    }
    case ALTOS_USER_YIELD:
        frame->rax=0;
        return task_schedule(frame,0);
    case ALTOS_USER_ID: frame->rax=task->native_process;break;
    case ALTOS_USER_TICKS: frame->rax=timer_ticks;break;
    case ALTOS_USER_MONOTONIC_US:
        frame->rax=clock_monotonic_us();
        break;
    case ALTOS_USER_WALL_US: {
        uint64_t utc=clock_utc_us();
        frame->rax=utc?utc:(uint64_t)ALTOS_USER_EIO;
        break;
    }
    case ALTOS_USER_GET_RANDOM: {
        uint64_t length=frame->rsi;
        frame->rax=0;
        if(!length)break;
        if(length>ALTOS_USER_RANDOM_MAX){
            frame->rax=(uint64_t)ALTOS_USER_EINVAL;
            break;
        }
        uint8_t bytes[ALTOS_USER_RANDOM_MAX];
        if(accounts_random(bytes,(unsigned)length))
            frame->rax=(uint64_t)ALTOS_USER_EIO;
        else if(process_copy(task->native_process,task->native_owner,
                             frame->rdi,bytes,(unsigned)length,1))
            frame->rax=(uint64_t)ALTOS_USER_EFAULT;
        else frame->rax=length;
        volatile uint8_t* clear=bytes;
        for(unsigned i=0;i<length;i++)clear[i]=0;
        break;
    }
    case ALTOS_USER_SLEEP_TICKS: {
        uint64_t ticks=frame->rdi;
        if(ticks>ALTOS_USER_SLEEP_MAX_TICKS) {
            frame->rax=(uint64_t)ALTOS_USER_EINVAL;
            break;
        }
        frame->rax=0;
        if(ticks) {
            uint64_t now=timer_ticks;
            if((int64_t)(now-task->native_deadline)>=0)
                return native_process_finish(frame,task,NATIVE_USER_TIMEOUT);
            uint64_t remaining=task->native_deadline-now;
            if(ticks>=remaining) {
                frame->rax=(uint64_t)ALTOS_USER_EINVAL;
                break;
            }
            task->wake_tick=now+ticks;
            task->state=TASK_SLEEPING;
        }
        return task_schedule(frame,0);
    }
    case ALTOS_USER_MAP_ANON: {
        process_space_t* space=process_find(task->native_process,task->native_owner);
        if (!space || !frame->rdi || frame->rdi > space->page_limit) {
            frame->rax=(uint64_t)ALTOS_USER_EINVAL;
            break;
        }
        uint64_t address=process_map_anon(space,(unsigned)frame->rdi);
        frame->rax=address ? address : (uint64_t)ALTOS_USER_ENOMEM;
        break;
    }
    case ALTOS_USER_UNMAP_ANON: {
        process_space_t* space=process_find(task->native_process,task->native_owner);
        if(!space||frame->rsi>space->page_limit||
           process_unmap_anon(space,frame->rdi,(unsigned)frame->rsi))frame->rax=(uint64_t)ALTOS_USER_EINVAL;
        else{
            native_futex_invalidate(space,frame->rdi,frame->rsi*PAGE_SIZE);
            frame->rax=0;
        }
        break;
    }
    case ALTOS_USER_SET_FS_BASE:
        if (frame->rdi && (frame->rdi < PROCESS_USER_BASE || frame->rdi >= PROCESS_USER_END)) {
            frame->rax = (uint64_t)ALTOS_USER_EINVAL;
            break;
        }
        task->native_fs_base = frame->rdi;
        native_write_msr(NATIVE_FS_BASE, task->native_fs_base);
        frame->rax = 0;
        break;
    case ALTOS_USER_GET_FS_BASE:
        frame->rax = native_read_msr(NATIVE_FS_BASE);
        break;
    case ALTOS_USER_CAP_ENTER: {
        process_space_t* space=process_find(task->native_process,task->native_owner);
        if (!space) frame->rax=(uint64_t)ALTOS_USER_EACCES;
        else {space->capability_mode=1;frame->rax=0;}
        break;
    }
    case ALTOS_USER_OPEN_RO:
    case ALTOS_USER_PATH_INFO:
    case ALTOS_USER_DNS_BEGIN:
    case ALTOS_USER_TCP_CONNECT: {
        const process_space_t* space=process_find(task->native_process,task->native_owner);
        if (!space || space->capability_mode) frame->rax=(uint64_t)ALTOS_USER_EACCES;
        else if (frame->rax==ALTOS_USER_OPEN_RO)
            frame->rax=native_file_open(task->native_process,task->native_owner,frame->rdi,frame->rsi);
        else if (frame->rax==ALTOS_USER_PATH_INFO)
            frame->rax=native_file_path_info(task->native_process,task->native_owner,frame->rdi,frame->rsi);
        else if (frame->rax==ALTOS_USER_DNS_BEGIN)frame->rax=native_dns_call(task,frame);
        else frame->rax=native_tcp_call(task,frame);
        break;
    }
    case ALTOS_USER_DNS_READ:
        frame->rax=native_dns_call(task,frame);
        break;
    case ALTOS_USER_IPC_WAIT: {
        const account_user_t* user=accounts_current();
        const process_space_t* space=process_find(task->native_process,task->native_owner);
        uint64_t ticks=frame->rdi, now=timer_ticks;
        if(!user||user->id!=task->native_owner||!space){
            frame->rax=(uint64_t)ALTOS_USER_EACCES;break;
        }
        if(ticks>ALTOS_USER_SLEEP_MAX_TICKS){
            frame->rax=(uint64_t)ALTOS_USER_EINVAL;break;
        }
        if((int64_t)(now-task->native_deadline)>=0)
            return native_process_finish(frame,task,NATIVE_USER_TIMEOUT);
        if(space->messages){frame->rax=1;break;}
        frame->rax=0;
        if(!ticks)break;
        if(ticks>=task->native_deadline-now){
            frame->rax=(uint64_t)ALTOS_USER_EINVAL;break;
        }
        task->wake_tick=now+ticks;
        task->native_ipc_waiting=1;
        task->state=TASK_SLEEPING;
        return task_schedule(frame,0);
    }
    case ALTOS_USER_IPC_SEND:
    case ALTOS_USER_IPC_SEND_PAGE:
    case ALTOS_USER_IPC_RECV:
    case ALTOS_USER_IPC_RECV_PAGE:
        frame->rax=native_ipc_call(task,frame);
        break;
    case ALTOS_GAME_PRESENT: case ALTOS_GAME_POLL:
        frame->rax=native_game_call(task,frame);
        break;
    case ALTOS_USER_WIDGET_INFO: case ALTOS_USER_WIDGET_BLIT: case ALTOS_USER_WIDGET_POLL:
        frame->rax=native_widget_call(task,frame);
        break;
    case ALTOS_USER_PREAD:
        frame->rax = native_file_pread(task->native_process, task->native_owner, frame->rdi,
                                       frame->rsi, frame->rdx, frame->r10);
        break;
    case ALTOS_USER_CLOSE:
        frame->rax = native_file_close(task->native_process, task->native_owner, frame->rdi);
        break;
    case ALTOS_USER_FILE_SIZE:
        frame->rax = native_file_size(task->native_process, task->native_owner, frame->rdi);
        break;
    case ALTOS_USER_TCP_SEND: case ALTOS_USER_TCP_RECV: case ALTOS_USER_TCP_PEEK:
    case ALTOS_USER_TCP_POLL: case ALTOS_USER_TCP_CLOSE:
        frame->rax = native_tcp_call(task,frame);
        break;
    case ALTOS_USER_WRITE: {
        if(!frame->rsi){frame->rax=0;break;}
        char text[ALTOS_USER_WRITE_MAX+1];
        if(frame->rsi>ALTOS_USER_WRITE_MAX||process_copy(task->native_process,task->native_owner,
            frame->rdi,text,(unsigned)frame->rsi,0)){
            frame->rax=(uint64_t)ALTOS_USER_EFAULT;
            break;
        }
        unsigned size=(unsigned)frame->rsi;
        for(unsigned i=0;i<size;i++)if((text[i]<' '||text[i]>126)&&text[i]!='\n')text[i]='?';
        text[size]=0;
#ifdef ALTOS_ENABLE_SPIDERMONKEY
        if(task->native_process==spidermonkey_terminal.process)native_spidermonkey_output(text,size);
        else
#endif
        {
            native_app_output(task->native_process,text,size);
            serial_print(text);
        }
        frame->rax=size;
        break;
    }
    default: frame->rax=(uint64_t)ALTOS_USER_ENOSYS;break;
    }
    return frame;
}

static void native_unreachable(void* argument){
    (void)argument;
    kernel_panic("A native process entered a kernel task bootstrap.");
}

/* Caller holds the preemption guard until the task and its process reference
 * are both published. Failure does not consume the prepared address space. */
static int native_publish(process_space_t* space,uint64_t entry,uint64_t stack,uint64_t worker_stack,
                          unsigned worker_pages,uint64_t arg,uint64_t arg2,uint64_t fs,uint64_t deadline,uint64_t* task_id){
    int rc=task_create(worker_stack?"native-worker":"native-elf",native_unreachable,NULL,task_id);
    if(!rc){
        kernel_task_t* task=&kernel_tasks[task_slot_by_id(*task_id)];
        interrupt_frame_t* frame=task->context;
        memset(frame,0,sizeof(*frame));
        frame->rip=entry;frame->rsp=stack-8;
        frame->rdi=arg;frame->rsi=arg2;
        frame->cs=USER_CODE_SELECTOR;frame->ss=USER_DATA_SELECTOR;
        frame->rflags=0x202; // Interrupts enabled; IOPL remains zero.
        task->native_owner=space->owner;task->native_process=space->id;
        task->native_worker_stack=worker_stack;
        task->native_worker_stack_pages=worker_pages;
        task->native_deadline=deadline;
        task->native_fs_base=fs;
        space->native_workers++;
    }
    return rc;
}

static int native_spawn(uint64_t process,uint32_t owner,uint64_t mode,uint64_t value,
                        unsigned budget_ticks,uint64_t* task_id){
    int rc=-1;
    kernel_preempt_enter();
    process_space_t* space=process_find(process,owner);
    if(space&&space->entry&&space->stack&&budget_ticks&&task_id&&!space->native_workers)
        rc=native_publish(space,space->entry,space->stack,0,0,mode,value,0,timer_ticks+budget_ticks,task_id);
    kernel_preempt_leave();
    return rc;
}

/* Called with IRQs masked. Validate only tracked user mappings, not a
 * kernel or an unbacked address. The caller owns the lifetime of its TLS. */
static int64_t native_thread_create(kernel_task_t* parent,uint64_t entry,uint64_t arg,uint64_t fs,uint64_t stack_bytes){
    if(stack_bytes>(uint64_t)ALTOS_USER_THREAD_STACK_MAX_PAGES*PAGE_SIZE)return ALTOS_USER_EINVAL;
    unsigned pages=stack_bytes?(unsigned)((stack_bytes+PAGE_SIZE-1)/PAGE_SIZE):ALTOS_USER_THREAD_STACK_PAGES;
    process_space_t* space=process_find(parent->native_process,parent->native_owner);
    if(!space||parent->stop_requested||(int64_t)(timer_ticks-parent->native_deadline)>=0)
        return ALTOS_USER_EAGAIN;
    const process_page_t* code=process_page(space,entry);
    if(!code||!(code->protection&PROCESS_EXEC))return ALTOS_USER_EACCES;
    if(fs){
        const process_page_t* tls=process_page(space,fs);
        if((fs&7)||!tls||!(tls->protection&PROCESS_WRITE))return ALTOS_USER_EFAULT;
    }
    if(space->native_workers>=1+NATIVE_WORKER_LIMIT)return ALTOS_USER_EAGAIN;
    if(pages>space->page_limit-space->pages)return ALTOS_USER_ENOMEM;
    for(unsigned index=0;index<NATIVE_WORKER_LIMIT;index++){
        const uint64_t base=NATIVE_WORKER_STACK_BASE+(uint64_t)index*NATIVE_WORKER_STACK_STRIDE;
        const uint64_t end=base+(uint64_t)pages*PAGE_SIZE;
        const uint64_t max_end=base+(uint64_t)ALTOS_USER_THREAD_STACK_MAX_PAGES*PAGE_SIZE;
        int occupied=0;
        for(uint64_t at=base-PAGE_SIZE;at<=max_end;at+=PAGE_SIZE)
            if(process_page(space,at)){occupied=1;break;}
        if(occupied)continue;
        unsigned mapped=0;
        for(;mapped<pages;mapped++){
            uint64_t at=base+mapped*PAGE_SIZE;
            if(process_map(space->id,space->owner,at,PROCESS_READ|PROCESS_WRITE))break;
            process_page(space,at)->protection|=PROCESS_THREAD_STACK;
        }
        uint64_t id=0;
        if(mapped==pages&&
           !native_publish(space,entry,end,base,pages,arg,0,fs,parent->native_deadline,&id))return (int64_t)id;
        native_worker_stack_release(space,base,mapped);
        return mapped==pages?ALTOS_USER_EAGAIN:ALTOS_USER_ENOMEM;
    }
    return ALTOS_USER_EAGAIN;
}

static int native_thread_self_test(uint32_t owner){
    static const int expected[]={37,58,61,73,76};
    static const unsigned modes[]={8,9,10,11,14};
    const uint64_t pages=pmm_free_pages,tables=vmm_table_pages;
    const int workers=task_user_count();
    for(unsigned i=0;i<sizeof(expected)/sizeof(expected[0]);i++){
        uint64_t task=0;
        uint64_t process=process_load_elf(owner,native_probe_elf,sizeof(native_probe_elf));
        if(!process)return -1;
        if(native_spawn(process,owner,modes[i],0,300,&task)){
            process_destroy(process,owner);
            return -1;
        }
        int status=0;
        if(task_join(task,&status,320)){
            task_cancel(task);task_reap(task);
            return -1;
        }
        if(status!=expected[i]||process_find(process,owner)||vmm_read_cr3()!=vmm_root||
           pages!=pmm_free_pages||tables!=vmm_table_pages||workers!=task_user_count())return -1;
    }
    /* Identical ELF addresses in separate processes must not share waiters. */
    uint64_t ids[2]={0},tasks[2]={0};
    int failed=0;
    for(unsigned i=0;i<2;i++){
        ids[i]=process_load_elf(owner,native_probe_elf,sizeof(native_probe_elf));
        if(!ids[i]||native_spawn(ids[i],owner,12+i,0,150,&tasks[i])){
            failed=1;break;
        }
        if(!i){
            int slot=task_slot_by_id(tasks[0]);
            for(unsigned n=0;n<15&&!kernel_tasks[slot].native_futex_address;n++)
                task_sleep(1);
            if(!kernel_tasks[slot].native_futex_address){failed=1;break;}
        }
    }
    for(unsigned i=0;i<2;i++){
        int status=0;
        if(tasks[i]){
            if(task_join(tasks[i],&status,160)){task_cancel(tasks[i]);task_reap(tasks[i]);failed=1;}
            else if(status!=74+(int)i)failed=1;
        }else if(ids[i]&&process_destroy(ids[i],owner))failed=1;
    }
    if(!failed)serial_print("ALTOS futex process isolation PASS.\r\n");
    return failed||pages!=pmm_free_pages||tables!=vmm_table_pages||workers!=task_user_count()?-1:0;
}

static int native_self_test(uint32_t owner){
    static const uint64_t modes[]={0,0,1,2};
    static const int expected[]={31,47,NATIVE_USER_FAULT,NATIVE_USER_TIMEOUT};
    uint64_t tasks[4]={0},spaces[4]={0};
    uint64_t pages=pmm_free_pages,tables=vmm_table_pages;
    int failed=0;
    for(unsigned i=0;i<4;i++){
        spaces[i]=process_load_elf(owner,native_probe_elf,sizeof(native_probe_elf));
        if(!spaces[i]||native_spawn(spaces[i],owner,modes[i],(unsigned)expected[i],
                                    modes[i]==2?25:200,&tasks[i])){
            failed=1;
            break;
        }
    }
    for(unsigned i=0;i<4;i++){
        if(tasks[i]){
            int status;
            if(task_join(tasks[i],&status,250)){
                task_cancel(tasks[i]);
                task_reap(tasks[i]);
                failed=1;
            }else if(status!=expected[i])failed=1;
        }else if(spaces[i])process_destroy(spaces[i],owner);
    }
    return failed||vmm_read_cr3()!=vmm_root||pages!=pmm_free_pages||tables!=vmm_table_pages?-1:0;
}

static int native_ipc_self_test(uint32_t owner){
    uint64_t tasks[2]={0},spaces[2]={0};
    uint64_t pages=pmm_free_pages,tables=vmm_table_pages;
    int workers=task_user_count(),failed=0;
    kernel_preempt_enter();
    spaces[0]=process_load_elf(owner,native_probe_elf,sizeof(native_probe_elf));
    spaces[1]=process_load_elf(owner,native_probe_elf,sizeof(native_probe_elf));
    if(!spaces[0]||!spaces[1]||
       native_spawn(spaces[0],owner,5,spaces[1],300,&tasks[0])||
       native_spawn(spaces[1],owner,6,spaces[0],300,&tasks[1]))failed=1;
    kernel_preempt_leave();
    for(unsigned i=0;i<2;i++){
        if(!tasks[i]){
            if(spaces[i]&&process_destroy(spaces[i],owner))failed=1;
            continue;
        }
        int status=0;
        if(failed||task_join(tasks[i],&status,350)){
            task_cancel(tasks[i]);
            task_reap(tasks[i]);
            failed=1;
        }else if(status)failed=1;
    }
    return failed||vmm_read_cr3()!=vmm_root||pages!=pmm_free_pages||
           tables!=vmm_table_pages||workers!=task_user_count()?-1:0;
}

/* Owns the prepared address space on both success and failure. */
static int native_wait_for_probe_bounded(uint64_t process,uint32_t owner,uint64_t mode,
                                          uint64_t value,unsigned ticks) {
    uint64_t task;
    if (native_spawn(process,owner,mode,value,ticks,&task)) {
        process_destroy(process, owner);
        return -1;
    }
    int status;
    if (task_join(task,&status,ticks+50)) {
        task_cancel(task);
        task_reap(task);
        return -1;
    }
    return status ? -1 : 0;
}

static int native_wait_for_probe(uint64_t process,uint32_t owner,uint64_t mode,uint64_t value) {
    return native_wait_for_probe_bounded(process,owner,mode,value,250);
}

static int native_widget_preview(uint32_t owner){
    if(!graphics_ready||native_widget.process||
       screen_surface.width<WIDGET_X+WIDGET_WIDTH||screen_surface.height<WIDGET_Y+WIDGET_HEIGHT)
        return -1;
    kernel_preempt_enter();
    uint64_t process=process_load_elf(owner,native_probe_elf,sizeof(native_probe_elf));
    gfx_surface_t saved={native_widget.saved,WIDGET_WIDTH,WIDGET_HEIGHT,WIDGET_WIDTH,
                         screen_surface.format,sizeof(native_widget.saved)};
    if(process){
        gfx_context_t backup;
        gfx_context_init(&backup,&saved);
        gfx_blit(&backup,0,0,&screen_surface,WIDGET_X,WIDGET_Y,WIDGET_WIDTH,WIDGET_HEIGHT);
        input_read_hardware();
        input_head=input_count=0;
        native_widget.pending=0;
        native_widget.owner=owner;
        native_widget.process=process;
        gfx_fill_box(&screen_context,WIDGET_X,WIDGET_Y,WIDGET_WIDTH,WIDGET_HEIGHT,0x23304A);
    }
    kernel_preempt_leave();
    if(!process)return -1;
    int status=native_wait_for_probe_bounded(process,owner,7,0,1500);
    kernel_preempt_enter();
    native_widget.process=0;
    native_widget.owner=0;
    native_widget.pending=0;
    input_read_hardware();
    input_head=input_count=0;
    if(!status){
        const volatile uint32_t* actual=screen_surface.pixels+(uint64_t)WIDGET_Y*screen_surface.stride+WIDGET_X;
        uint32_t format=screen_surface.format;
        if((*actual&0xFFFFFF)!=gfx_native_color(0x4eaf52,format)||
           (actual[16]&0xFFFFFF)!=gfx_native_color(0x2b6de0,format)||
           (actual[(uint64_t)(WIDGET_HEIGHT-1)*screen_surface.stride+WIDGET_WIDTH-1]&0xFFFFFF)!=
              gfx_native_color(0x2b6de0,format))status=-1;
    }
    gfx_blit(&screen_context,WIDGET_X,WIDGET_Y,&saved,0,0,WIDGET_WIDTH,WIDGET_HEIGHT);
    kernel_preempt_leave();
    return status;
}

static int native_network_self_test(uint32_t owner,const uint8_t* elf,unsigned size,
                                    uint64_t mode,uint64_t arg,const char* status_label) {
    uint64_t pages=pmm_free_pages,tables=vmm_table_pages;
    uint64_t process=process_load_elf(owner,elf,size);
    if(!process)return -1;
    uint64_t task;
    unsigned budget=12u*ALTOS_USER_TIMER_HZ;
    if(native_spawn(process,owner,mode,arg,budget,&task)) {
        process_destroy(process,owner);
        return -1;
    }
    uint64_t due=timer_ticks+budget+50;
    int status=-1,result;
    do {
        hardware_pump();
        result=task_join(task,&status,0);
        if(result!=-2||task_sleep(1))break;
    } while(timer_ticks<due);
    if(result) {task_cancel(task);task_reap(task);}
    hardware_pump();
    if(status) {
        fb_print(status_label,0xFF8888);
        if(status<0)fb_print("-",0xFF8888);
        fb_print_decimal((unsigned)(status<0?-status:status),0xFF8888);
        fb_print("\n",0xFF8888);
    }
    return result||status||vmm_read_cr3()!=vmm_root||pages!=pmm_free_pages||tables!=vmm_table_pages?-1:0;
}

static int native_tcp_self_test(uint32_t owner,uint32_t address,unsigned port,int nspr) {
    const uint8_t* elf=nspr?nspr_probe_elf:native_probe_elf;
    unsigned size=nspr?sizeof(nspr_probe_elf):sizeof(native_probe_elf);
    return native_network_self_test(owner,elf,size,nspr?1:4,((uint64_t)address<<16)|port,
                                    "TCP probe exit status: ");
}

static int native_embedded_self_test(uint32_t owner, const uint8_t* elf, unsigned size) {
    uint64_t pages = pmm_free_pages, tables = vmm_table_pages;
    uint64_t process = process_load_elf(owner, elf, size);
    if (!process) return -1;
    int result = native_wait_for_probe(process, owner, 0, 0);
    return result || vmm_read_cr3()!=vmm_root || pages!=pmm_free_pages || tables!=vmm_table_pages ? -1 : 0;
}

static int native_nspr_self_test(uint32_t owner) {
    return native_embedded_self_test(owner, nspr_probe_elf, sizeof(nspr_probe_elf));
}

static int native_gecko_self_test(uint32_t owner) {
    return native_embedded_self_test(owner, gecko_probe_elf, sizeof(gecko_probe_elf));
}

#ifdef ALTOS_ENABLE_SPIDERMONKEY
/* Only the engine linked by the build receives these additional resources. */
extern const uint8_t spidermonkey_probe_elf[],spidermonkey_probe_elf_end[];

static uint64_t native_spidermonkey_prepare(uint32_t owner) {
    enum { image_limit=32u*1024u*1024u,pages_limit=16384u,stack_pages=128u };
    uintptr_t size=(uintptr_t)spidermonkey_probe_elf_end-(uintptr_t)spidermonkey_probe_elf;
    if(size>image_limit)return 0;
    uint64_t process=process_load_elf_bounded(owner,spidermonkey_probe_elf,(unsigned)size,
                                             image_limit,pages_limit,stack_pages);
    if(!process){serial_print("[SpiderMonkey] ");serial_print(process_error);serial_print("\r\n");}
    return process;
}

static int native_spidermonkey_self_test(uint32_t owner) {
    uint64_t pages=pmm_free_pages,tables=vmm_table_pages,heap=heap_available_bytes();
    kernel_preempt_enter();
    uint64_t process=native_spidermonkey_prepare(owner);
    kernel_preempt_leave();
    if(!process)return -1;
    int result=native_wait_for_probe_bounded(process,owner,ALTOS_SPIDERMONKEY_SELF_TEST,0,
                                             60u*ALTOS_USER_TIMER_HZ);
    return result||vmm_read_cr3()!=vmm_root||pages!=pmm_free_pages||tables!=vmm_table_pages||
           heap!=heap_available_bytes()?-1:0;
}

static const char* native_spidermonkey_complete(int result) {
    spidermonkey_terminal.process=spidermonkey_terminal.task=0;
    fb_print(spidermonkey_terminal.output,0xD5EAE3);
    if(spidermonkey_terminal.length&&
       spidermonkey_terminal.output[spidermonkey_terminal.length-1]!='\n')fb_putchar('\n',0xD5EAE3);
    if(spidermonkey_terminal.truncated)fb_print("[SpiderMonkey output truncated]\n",0xF6CC79);
    return result?"SpiderMonkey script failed.\n":"SpiderMonkey script exited successfully.\n";
}

static int native_spidermonkey_poll(void) {
    if(!spidermonkey_terminal.task)return 0;
    int status;
    int result=task_join(spidermonkey_terminal.task,&status,0);
    if(result==-2)return 0;
    if(result){
        task_cancel(spidermonkey_terminal.task);
        task_reap(spidermonkey_terminal.task);
    }
    fb_print(native_spidermonkey_complete(result||status),0xD5EAE3);
    return 1;
}

static void native_spidermonkey_cancel(void) {
    if(!spidermonkey_terminal.task)return;
    task_cancel(spidermonkey_terminal.task);
    task_reap(spidermonkey_terminal.task);
    memset(&spidermonkey_terminal,0,sizeof(spidermonkey_terminal));
}

static const char* native_spidermonkey_script(const char* path,const account_user_t* user,
                                             int background) {
    if(spidermonkey_terminal.process)return "A SpiderMonkey script is already running.\n";
    unsigned length=accounts_length(path,FS_PATH_MAX);
    unsigned home_length=accounts_length(user->home,FS_PATH_MAX);
    if(length>=FS_PATH_MAX||length<=home_length+1||path[home_length]!='/'||
       !native_file_path_valid(path,length)||!fs_name_equals(path,home_length,user->home)||
       !document_suffix(path,"JS"))
        return "Choose a .js file in your profile.\n";

    native_file_t file={0};
    kernel_preempt_enter();
    int read_result=native_file_snapshot(path,user->home,&file);
    kernel_preempt_leave();
    if(read_result==ALTOS_USER_EACCES)return "Choose a .js file in your profile.\n";
    if(read_result==ALTOS_USER_EFBIG)return "SpiderMonkey script exceeds 65535 bytes.\n";
    if(read_result)return "Could not read SpiderMonkey script.\n";
    if(file.size>ALTOS_SPIDERMONKEY_SCRIPT_MAX){
        native_file_drop(&file);
        return "SpiderMonkey script exceeds 65535 bytes.\n";
    }
    for(unsigned i=0;i<file.size;i++)if(!file.bytes[i]){
        native_file_drop(&file);
        return "SpiderMonkey script contains a NUL byte.\n";
    }

    kernel_preempt_enter();
    uint64_t process=native_spidermonkey_prepare(user->id);
    process_space_t* space=process_find(process,user->id);
    uint64_t source=process_map_anon(space,ALTOS_SPIDERMONKEY_SCRIPT_CAPACITY/PAGE_SIZE);
    /* Anonymous pages are zero-filled, including the byte after the source. */
    if(process&&(!source||process_copy(process,user->id,source,file.bytes,file.size,1))){
        process_destroy(process,user->id);
        process=0;
    }
    native_file_drop(&file);
    if(process){
        // The launcher supplies the source directly. The evaluator needs no path or endpoint lookup.
        space->capability_mode=1;
        spidermonkey_terminal.process=process;
        spidermonkey_terminal.length=spidermonkey_terminal.truncated=0;
        spidermonkey_terminal.output[0]=0;
    }
    kernel_preempt_leave();
    if(!process)return "Could not start SpiderMonkey.\n";

    unsigned budget=10u*ALTOS_USER_TIMER_HZ;
    if(!background)
        return native_spidermonkey_complete(native_wait_for_probe_bounded(
            process,user->id,ALTOS_SPIDERMONKEY_EVAL,source,budget));
    if(native_spawn(process,user->id,ALTOS_SPIDERMONKEY_EVAL,source,budget,
                    &spidermonkey_terminal.task)){
        process_destroy(process,user->id);
        spidermonkey_terminal.process=0;
        return "Could not start SpiderMonkey.\n";
    }
    return "SpiderMonkey script started.\n";
}
#endif

static int native_file_self_test(const account_user_t* user) {
    char path[FS_PATH_MAX];
    static const char leaf[] = "Documents/ABI.TST";
    if (fs_join_path(user->home, leaf, path)) return -1;
    uint64_t pages = pmm_free_pages, tables = vmm_table_pages, heap = heap_available_bytes();
    uint64_t process = process_load_elf(user->id, native_probe_elf, sizeof(native_probe_elf));
    if (!process) return -1;
    process_space_t* space = process_find(process, user->id);
    uint64_t scratch = process_map_anon(space, 1);
    if (!scratch || process_copy(process, user->id, scratch, path,
                                  (unsigned)fs_string_length(path)+1, 1)) {
        process_destroy(process, user->id);
        return -1;
    }
    int result = native_wait_for_probe(process, user->id, 3, scratch);
    return result || vmm_read_cr3()!=vmm_root || pages!=pmm_free_pages || tables!=vmm_table_pages ||
           heap!=heap_available_bytes() ? -1 : 0;
}

#endif
#endif
