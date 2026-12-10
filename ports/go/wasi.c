/* A bounded WASI Preview 1 command environment, no preopened directories,
 * sockets, environment variables, or filesystem mutation. */
#include "goapp.h"
#include "../../programs/native/syscall.h"
#include <string.h>

struct w2c_wasi__snapshot__preview1 { w2c_goapp* module; };
static w2c_goapp app;
static struct w2c_wasi__snapshot__preview1 wasi={&app};
static const char arg0[]="goapp";

enum {W_OK=0,W_BADF=8,W_FAULT=21,W_INVAL=28,W_IO=29,W_NOSYS=52,W_SPIPE=70,W_NOTCAPABLE=76};
int go_write(const char*,size_t);
__attribute__((noreturn)) void go_exit(unsigned);

static uint8_t* window(struct w2c_wasi__snapshot__preview1* w,u32 at,uint64_t length){
    wasm_rt_memory_t* m=w2c_goapp_memory(w->module);
    return (uint64_t)at<=m->size&&length<=m->size-at?m->data+at:NULL;
}
static u32 read32(const uint8_t* p){u32 x;memcpy(&x,p,sizeof(x));return x;}
static void write32(uint8_t* p,u32 x){memcpy(p,&x,sizeof(x));}

u32 w2c_wasi__snapshot__preview1_args_sizes_get(struct w2c_wasi__snapshot__preview1* w,u32 n,u32 bytes){
    uint8_t* a=window(w,n,4),*b=window(w,bytes,4);
    if(!a||!b)return W_FAULT;
    write32(a,1);write32(b,sizeof(arg0));return W_OK;
}
u32 w2c_wasi__snapshot__preview1_args_get(struct w2c_wasi__snapshot__preview1* w,u32 slots,u32 data){
    uint8_t* a=window(w,slots,4),*b=window(w,data,sizeof(arg0));
    if(!a||!b)return W_FAULT;
    memcpy(b,arg0,sizeof(arg0));write32(a,data);return W_OK;
}
u32 w2c_wasi__snapshot__preview1_environ_sizes_get(struct w2c_wasi__snapshot__preview1* w,u32 n,u32 bytes){
    uint8_t* a=window(w,n,4),*b=window(w,bytes,4);
    if(!a||!b)return W_FAULT;
    write32(a,0);write32(b,0);return W_OK;
}
u32 w2c_wasi__snapshot__preview1_environ_get(struct w2c_wasi__snapshot__preview1* w,u32 slots,u32 data){
    (void)w;(void)slots;(void)data;return W_OK;
}
u32 w2c_wasi__snapshot__preview1_clock_time_get(struct w2c_wasi__snapshot__preview1* w,u32 id,u64 precision,u32 out){
    (void)precision;
    uint8_t* y=window(w,out,8);
    if(!y)return W_FAULT;
    if(id>1)return W_INVAL;
    const int64_t us=altos_user_call(id?ALTOS_USER_MONOTONIC_US:ALTOS_USER_WALL_US,0,0);
    if(us<0||(uint64_t)us>UINT64_MAX/1000)return W_IO;
    const uint64_t ns=(uint64_t)us*1000;
    memcpy(y,&ns,8);
    return W_OK;
}
u32 w2c_wasi__snapshot__preview1_fd_write(struct w2c_wasi__snapshot__preview1* w,u32 fd,u32 vectors,u32 n,u32 out){
    if(fd!=1&&fd!=2)return W_BADF;
    if(n>64)return W_INVAL;
    uint8_t* wrote=window(w,out,4),*iov=window(w,vectors,(uint64_t)n*8);
    if(!wrote||!iov)return W_FAULT;
    uint64_t total=0;
    for(u32 i=0;i<n;i++){
        u32 addr=read32(iov+8*i),len=read32(iov+8*i+4);
        if(!window(w,addr,len))return W_FAULT;
        total+=len;
    }
    if(total>65536)return W_INVAL;
    for(u32 i=0;i<n;i++){
        u32 addr=read32(iov+8*i),len=read32(iov+8*i+4);
        if(go_write((const char*)window(w,addr,len),len))return W_IO;
    }
    write32(wrote,(u32)total);
    return W_OK;
}
u32 w2c_wasi__snapshot__preview1_fd_read(struct w2c_wasi__snapshot__preview1* w,u32 fd,u32 iov,u32 n,u32 out){
    if(fd)return W_BADF;
    if(n>64)return W_INVAL;
    uint8_t* count=window(w,out,4),*vec=window(w,iov,(uint64_t)n*8);
    if(!count||!vec)return W_FAULT;
    for(u32 i=0;i<n;i++)if(!window(w,read32(vec+i*8),read32(vec+i*8+4)))return W_FAULT;
    write32(count,0);return W_OK; /* Standard input has no source; EOF. */
}
u32 w2c_wasi__snapshot__preview1_fd_fdstat_get(struct w2c_wasi__snapshot__preview1* w,u32 fd,u32 out){
    if(fd>2)return W_BADF;
    uint8_t* p=window(w,out,24);
    if(!p)return W_FAULT;
    memset(p,0,24);p[0]=2; /* character device, not a seekable file */
    uint64_t rights=fd?UINT64_C(64):UINT64_C(2);
    memcpy(p+8,&rights,8);return W_OK;
}
u32 w2c_wasi__snapshot__preview1_random_get(struct w2c_wasi__snapshot__preview1* w,u32 at,u32 n){
    uint8_t* p=window(w,at,n);
    if(!p)return W_FAULT;
    if(n>4096)return W_INVAL;
    while(n){
        const u32 size=n>ALTOS_USER_RANDOM_MAX?ALTOS_USER_RANDOM_MAX:n;
        if(altos_user_call(ALTOS_USER_GET_RANDOM,(uintptr_t)p,size)!=(int64_t)size)return W_IO;
        p+=size;n-=size;
    }
    return W_OK;
}
u32 w2c_wasi__snapshot__preview1_fd_close(struct w2c_wasi__snapshot__preview1* w,u32 fd){(void)w;(void)fd;return W_BADF;}
u32 w2c_wasi__snapshot__preview1_fd_seek(struct w2c_wasi__snapshot__preview1* w,u32 fd,u64 off,u32 whence,u32 output){
    (void)w;(void)off;(void)whence;(void)output;return fd>2?W_BADF:W_SPIPE;
}
u32 w2c_wasi__snapshot__preview1_fd_filestat_get(struct w2c_wasi__snapshot__preview1* w,u32 fd,u32 out){
    (void)w;(void)fd;(void)out;return W_BADF;
}
u32 w2c_wasi__snapshot__preview1_fd_prestat_get(struct w2c_wasi__snapshot__preview1* w,u32 fd,u32 out){
    (void)w;(void)fd;(void)out;return W_BADF;
}
u32 w2c_wasi__snapshot__preview1_fd_prestat_dir_name(struct w2c_wasi__snapshot__preview1* w,u32 fd,u32 out,u32 len){
    (void)w;(void)fd;(void)out;(void)len;return W_BADF;
}
u32 w2c_wasi__snapshot__preview1_fd_fdstat_set_flags(struct w2c_wasi__snapshot__preview1* w,u32 fd,u32 flags){
    (void)w;(void)flags;return fd>2?W_BADF:W_NOSYS;
}
u32 w2c_wasi__snapshot__preview1_poll_oneoff(struct w2c_wasi__snapshot__preview1* w,u32 input,u32 out,u32 n,u32 events){
    (void)w;(void)input;(void)out;(void)n;(void)events;return W_NOSYS;
}
void w2c_wasi__snapshot__preview1_proc_exit(struct w2c_wasi__snapshot__preview1* w,u32 code){(void)w;go_exit(code);}

int main(void){
    wasm_rt_init();
    wasm2c_goapp_instantiate(&app,&wasi);
    w2c_goapp_0x5Fstart(&app);
    wasm2c_goapp_free(&app);
    wasm_rt_free();
    return 0;
}
