/* Single-threaded wasm2c runtime for the ALTOS Go/WASI target. */
#include "goapp.h"
#include "../../programs/native/syscall.h"
#include <math.h>
#include <stdint.h>
#include <string.h>

#define GO_MEMORY_LIMIT (4u*65536u)
uint32_t wasm_rt_call_stack_depth;
static int initialized;

int go_write(const char* data,size_t len) {
    while (len) {
        size_t part=len>ALTOS_USER_WRITE_MAX?ALTOS_USER_WRITE_MAX:len;
        int64_t n=altos_user_call(ALTOS_USER_WRITE,(uintptr_t)data,part);
        if(n<=0||(uint64_t)n>part)return -1;
        data+=n;len-=n;
    }
    return 0;
}
__attribute__((noreturn)) void go_exit(unsigned code) {
    altos_user_call(ALTOS_USER_EXIT,code,0);
    __builtin_trap();
}
void* memcpy(void* d,const void* s,size_t n) {
    uint8_t* out=d;const uint8_t* in=s;
    for(size_t i=0;i<n;i++)out[i]=in[i];
    return d;
}
void* memset(void* d,int byte,size_t n) {
    uint8_t* out=d;for(size_t i=0;i<n;i++)out[i]=(uint8_t)byte;
    return d;
}
void* memmove(void* d,const void* s,size_t n) {
    uint8_t* out=d;const uint8_t* in=s;
    if((uintptr_t)out<(uintptr_t)in)return memcpy(d,s,n);
    while(n){--n;out[n]=in[n];}
    return d;
}
size_t strlen(const char* s){size_t n=0;while(s[n])n++;return n;}
int memcmp(const void* a,const void* b,size_t n){
    const uint8_t* x=a,*y=b;for(size_t i=0;i<n;i++)if(x[i]!=y[i])return x[i]<y[i]?-1:1;
    return 0;
}
__attribute__((noreturn)) void abort(void) {
    static const char line[]="[ALTOS Go] WASM runtime limit or invariant failure.\n";
    go_write(line,sizeof(line)-1);go_exit(120);
}
__attribute__((noreturn)) void sm_assert_fail(void){abort();}
__attribute__((noreturn)) void wasm_rt_trap(wasm_rt_trap_t reason) {
    char line[]="[ALTOS Go] WASM trap 00\n";
    line[21]='0'+(unsigned)reason/10;line[22]='0'+(unsigned)reason%10;
    go_write(line,sizeof(line)-1);go_exit(121);
}
void wasm_rt_init(void){initialized=1;wasm_rt_call_stack_depth=0;}
bool wasm_rt_is_initialized(void){return initialized!=0;}
void wasm_rt_free(void){initialized=0;}

static void* map_bytes(uint64_t length) {
    if(!length)return NULL;
    uint64_t pages=(length+ALTOS_USER_PAGE_SIZE-1)/ALTOS_USER_PAGE_SIZE;
    int64_t address=altos_user_call(ALTOS_USER_MAP_ANON,pages,0);
    return address>0?(void*)(uintptr_t)address:NULL;
}
static void unmap_bytes(void* region,uint64_t bytes) {
    if(region&&altos_user_call(ALTOS_USER_UNMAP_ANON,(uintptr_t)region,
                               (bytes+ALTOS_USER_PAGE_SIZE-1)/ALTOS_USER_PAGE_SIZE))abort();
}
void wasm_rt_allocate_memory(wasm_rt_memory_t* m,uint64_t initial,uint64_t maximum,bool is64,uint32_t page_size){
    if(is64||page_size!=65536||initial>maximum||initial>GO_MEMORY_LIMIT/65536)abort();
    memset(m,0,sizeof(*m));
    m->data=map_bytes(GO_MEMORY_LIMIT);
    if(!m->data)abort();
    m->page_size=page_size;m->pages=initial;m->max_pages=maximum;m->size=initial*page_size;
    m->data_end=m->data+m->size;m->is64=false;
}
uint64_t wasm_rt_grow_memory(wasm_rt_memory_t* m,uint64_t pages){
    const uint64_t old=m->pages;
    if(pages>m->max_pages-old||pages>GO_MEMORY_LIMIT/65536-old)return UINT64_MAX;
    m->pages+=pages;m->size=m->pages*65536;m->data_end=m->data+m->size;
    return old;
}
void wasm_rt_free_memory(wasm_rt_memory_t* m){unmap_bytes(m->data,GO_MEMORY_LIMIT);memset(m,0,sizeof(*m));}
void wasm_rt_allocate_funcref_table(wasm_rt_funcref_table_t* t,uint32_t initial,uint32_t maximum){
    if(initial>256||initial>maximum)abort();
    uint64_t bytes=(uint64_t)initial*sizeof(*t->data);
    t->data=map_bytes(bytes);if(bytes&&!t->data)abort();
    t->size=initial;t->max_size=maximum;
}
void wasm_rt_free_funcref_table(wasm_rt_funcref_table_t* t){
    unmap_bytes(t->data,(uint64_t)t->size*sizeof(*t->data));
    memset(t,0,sizeof(*t));
}
/* Portable x86-64 WASM floating helpers. A Go program need not use floats. */
double trunc(double x){union{double d;uint64_t u;}v={x};int e=(int)((v.u>>52)&2047)-1023;if(e>=52)return x;if(e<0)v.u&=~((UINT64_C(1)<<63)-1);else v.u&=~((UINT64_C(1)<<(52-e))-1);return v.d;}
float truncf(float x){union{float f;uint32_t u;}v={x};int e=(int)((v.u>>23)&255)-127;if(e>=23)return x;if(e<0)v.u&=0x80000000u;else v.u&=~((1u<<(23-e))-1);return v.f;}
double floor(double x){double y=trunc(x);return x<y?y-1:y;}
double ceil(double x){double y=trunc(x);return x>y?y+1:y;}
float floorf(float x){float y=truncf(x);return x<y?y-1:y;}
float ceilf(float x){float y=truncf(x);return x>y?y+1:y;}
double nearbyint(double x){if(!(fabs(x)<4503599627370496.0))return x;int64_t n;__asm__("cvtsd2si %1,%0":"=r"(n):"x"(x));double r=(double)n;return r==0?__builtin_copysign(0.0,x):r;}
float nearbyintf(float x){return (float)nearbyint((double)x);}
double sqrt(double x){double y;__asm__("sqrtsd %1,%0":"=x"(y):"x"(x));return y;}
float sqrtf(float x){float y;__asm__("sqrtss %1,%0":"=x"(y):"x"(x));return y;}
