/* Firefox port preparation: owned address spaces, ELF64 loading and bounded IPC.
 * The native executor uses these address spaces for static user-mode ELF tasks. */
#ifndef ALTOS_PROCESS_RUNTIME_H
#define ALTOS_PROCESS_RUNTIME_H
#define PROCESS_LIMIT 8
#define PROCESS_PAGES 128
#define PROCESS_MESSAGES ALTOS_USER_IPC_QUEUE
#define PROCESS_MESSAGE_BYTES ALTOS_USER_IPC_BYTES
#define PROCESS_USER_BASE ALTOS_USER_VIRTUAL_BASE
#define PROCESS_USER_END (PROCESS_USER_BASE+UINT64_C(0x40000000))
enum {PROCESS_READ=1,PROCESS_WRITE=2,PROCESS_EXEC=4};
#define PROCESS_ANON_BASE (PROCESS_USER_BASE + UINT64_C(0x20000000))
#define PROCESS_ANON 8u /* Ownership metadata, independent of PTE permissions. */
#define PROCESS_THREAD_STACK 16u /* Kernel-managed, never user-unmapped or shared with another process. */
typedef struct {uint64_t address,physical;unsigned protection;} process_page_t;
typedef struct {
    altos_user_ipc_message_t info;
    uint64_t page; /* Nonzero: one snapshot frame owned by this queue entry. */
} process_message_t;
typedef struct {
    uint64_t id,root,entry,stack;uint32_t owner;unsigned pages,messages,page_limit,capability_mode,native_workers;
    process_page_t* page;
    process_page_t small_pages[PROCESS_PAGES];
    process_message_t message[PROCESS_MESSAGES];
} process_space_t;
static process_space_t process_spaces[PROCESS_LIMIT];
static uint64_t process_next_id=1;
static int process_compare(const void* left,const void* right,unsigned size){const uint8_t* a=left,*b=right;for(unsigned i=0;i<size;i++)if(a[i]!=b[i])return 1;return 0;}
static const char* process_error="Process address spaces ready";

static int process_fail(const char* error){process_error=error;return -1;}
static process_space_t* process_find(uint64_t id,uint32_t owner){
    if(!id||!owner)return NULL;
    for(unsigned i=0;i<PROCESS_LIMIT;i++)if(process_spaces[i].id==id&&process_spaces[i].owner==owner)return &process_spaces[i];
    return NULL;
}
static int process_address(uint64_t address){return address>=PROCESS_USER_BASE&&address<PROCESS_USER_END&&!(address&4095);}
static unsigned process_page_index(const process_space_t* p,uint64_t address){
    unsigned low=0,high=p->pages;
    while(low<high){
        unsigned mid=low+(high-low)/2;
        if(p->page[mid].address<address)low=mid+1;else high=mid;
    }
    return low;
}
static process_page_t* process_page(process_space_t* p,uint64_t address){
    address&=~UINT64_C(4095);
    unsigned i=process_page_index(p,address);
    return i<p->pages&&p->page[i].address==address?&p->page[i]:NULL;
}
static uint64_t process_create_bounded(uint32_t owner,unsigned page_limit){
    if(!owner||!vmm_ready||!vmm_nx_enabled){process_fail("User address spaces require VMM, NX and an authenticated owner");return 0;}
    if(vmm_table(vmm_root)[1]&VMM_PRESENT){process_fail("Dedicated user address window is occupied");return 0;}
    for(unsigned i=0;i<PROCESS_LIMIT;i++)if(!process_spaces[i].id){
        uint64_t root=vmm_new_table();if(!root){process_fail("No memory for process root");return 0;}
        process_space_t* p=&process_spaces[i];memset(p,0,sizeof(*p));
        p->page=page_limit==PROCESS_PAGES?p->small_pages:kmalloc(page_limit*sizeof(*p->page));
        if(!p->page){vmm_free_table(root);process_fail("No memory for user page records");return 0;}
        p->root=root;p->owner=owner;p->page_limit=page_limit;
        uint64_t* table=vmm_table(root);const uint64_t* kernel=vmm_table(vmm_root);
        for(unsigned n=0;n<512;n++)table[n]=kernel[n]&~UINT64_C(4);
        table[1]=0;p->id=process_next_id++;if(!process_next_id)process_next_id=1;
        return p->id;
    }process_fail("Eight prepared processes maximum");return 0;
}
static uint64_t process_create(uint32_t owner){return process_create_bounded(owner,PROCESS_PAGES);}
static int process_map_physical(process_space_t* p,uint64_t address,uint64_t physical,unsigned protection){
    unsigned pos=process_page_index(p,address);
    if(!process_address(address)||!physical||p->pages==p->page_limit||
       (pos<p->pages&&p->page[pos].address==address)||
       !(protection&PROCESS_READ)||(protection&~7u)||((protection&(PROCESS_WRITE|PROCESS_EXEC))==(PROCESS_WRITE|PROCESS_EXEC)))
        return process_fail("Invalid, overlapping or writable executable user mapping");
    uint64_t created[3];uint64_t* slots[3];unsigned count=0;uint64_t current=p->root;
    for(unsigned level=4;level>1;level--){uint64_t* table=vmm_table(current);unsigned index=(address>>(12+9*(level-1)))&511;
        if(!(table[index]&VMM_PRESENT)){
            uint64_t child=vmm_new_table();if(!child)goto rollback;
            slots[count]=&table[index];created[count++]=child;table[index]=child|VMM_PRESENT|VMM_WRITE|4;
        }else if(table[index]&VMM_LARGE)goto rollback;
        current=table[index]&VMM_ADDRESS_MASK;
    }
    vmm_table(current)[(address>>12)&511]=physical|VMM_PRESENT|4|
        ((protection&PROCESS_WRITE)?VMM_WRITE:0)|((protection&PROCESS_EXEC)?0:VMM_NX);
    for(unsigned i=p->pages;i>pos;i--)p->page[i]=p->page[i-1];
    p->page[pos]=(process_page_t){address,physical,protection};p->pages++;return 0;
rollback:
    while(count){count--;*slots[count]=0;vmm_free_table(created[count]);}
    return process_fail("No memory for user page tables");
}
static int process_map(uint64_t id,uint32_t owner,uint64_t address,unsigned protection){
    process_space_t* p=process_find(id,owner);if(!p)return process_fail("Process ownership denied");
    uint64_t frame=pmm_alloc_page();if(!frame)return process_fail("No memory for user page");
    memset(vmm_table(frame),0,PAGE_SIZE);
    int result=process_map_physical(p,address,frame,protection);if(result)pmm_free_page(frame);return result;
}
static int process_physical_referenced(uint64_t physical){
    for(unsigned i=0;i<PROCESS_LIMIT;i++)if(process_spaces[i].id&&process_spaces[i].page_limit==PROCESS_PAGES)
        for(unsigned n=0;n<process_spaces[i].pages;n++)if(process_spaces[i].page[n].physical==physical)return 1;
    return 0;
}

static uint64_t process_detach_page(process_space_t* space, process_page_t* page) {
    uint64_t address = page->address;
    uint64_t physical = page->physical;
    uint64_t table = space->root;
    for (unsigned level = 4; level > 1; level--) {
        unsigned index = (address >> (12 + 9*(level-1))) & 511;
        table = vmm_table(table)[index] & VMM_ADDRESS_MASK;
    }
    vmm_table(table)[(address >> 12) & 511] = 0;
    if (vmm_read_cr3() == space->root) vmm_invalidate(address);
    unsigned pos=(unsigned)(page-space->page);
    space->pages--;
    for(;pos<space->pages;pos++)space->page[pos]=space->page[pos+1];
    return physical;
}

static void process_release_anon_page(process_space_t* space, process_page_t* page) {
    uint64_t physical=process_detach_page(space,page);
    if (space->page_limit!=PROCESS_PAGES || !process_physical_referenced(physical)) pmm_free_page(physical);
}

static uint64_t process_anon_end(const process_space_t* space){
    return PROCESS_ANON_BASE+(uint64_t)space->page_limit*PAGE_SIZE;
}

static int process_unmap_anon(process_space_t* space, uint64_t address, unsigned pages) {
    if (!space || !pages || (address & (PAGE_SIZE-1)) || address < PROCESS_ANON_BASE ||
        address >= process_anon_end(space) || pages > (process_anon_end(space)-address)/PAGE_SIZE)
        return -1;
    for (unsigned i = 0; i < pages; i++) {
        process_page_t* page = process_page(space, address + i*PAGE_SIZE);
        if (!page || !(page->protection & PROCESS_ANON)) return -1;
    }
    for (unsigned i = 0; i < pages; i++)
        process_release_anon_page(space, process_page(space, address + i*PAGE_SIZE));
    /* Keep the aperture's small page-table branch until process exit. */
    return 0;
}

static uint64_t process_map_anon(process_space_t* space, unsigned pages) {
    if (!space || !pages || pages > space->page_limit-space->pages) return 0;
    unsigned run = 0;
    uint64_t address = PROCESS_ANON_BASE;
    for (uint64_t current = PROCESS_ANON_BASE; current < process_anon_end(space); current += PAGE_SIZE) {
        if (process_page(space, current)) {
            run = 0;
            address = current + PAGE_SIZE;
        } else if (++run == pages) {
            unsigned mapped = 0;
            for (; mapped < pages; mapped++) {
                if (process_map(space->id, space->owner, address + mapped*PAGE_SIZE,
                                PROCESS_READ|PROCESS_WRITE)) break;
                process_page(space,address+mapped*PAGE_SIZE)->protection |= PROCESS_ANON;
            }
            if (mapped == pages) return address;
            if (mapped) process_unmap_anon(space, address, mapped);
            return 0;
        }
    }
    return 0;
}
/* Map a uniquely owned snapshot into the anonymous aperture. Ownership
 * remains with the queue until the caller has copied out the metadata. */
static uint64_t process_map_snapshot(process_space_t* space,uint64_t physical){
    if(space->pages==space->page_limit)return 0;
    for(uint64_t address=PROCESS_ANON_BASE;address<process_anon_end(space);address+=PAGE_SIZE){
        if(process_page(space,address))continue;
        if(process_map_physical(space,address,physical,PROCESS_READ))return 0;
        process_page(space,address)->protection|=PROCESS_ANON;
        return address;
    }
    return 0;
}
static int process_destroy(uint64_t id,uint32_t owner){
    process_space_t* p=process_find(id,owner);if(!p)return process_fail("Process ownership denied");
    if(p->native_workers)return process_fail("Process still owns native tasks");
    while(p->pages){uint64_t physical=p->page[--p->pages].physical;
        if(p->page_limit!=PROCESS_PAGES||!process_physical_referenced(physical))pmm_free_page(physical);
    }
    for(unsigned i=0;i<p->messages;i++)
        if(p->message[i].page)pmm_free_page(p->message[i].page);
    /* Only PML4[1] is private. Borrowed kernel mappings must never be freed. */
    uint64_t* root=vmm_table(p->root);
    if(root[1]&VMM_PRESENT)vmm_destroy_tree(root[1]&VMM_ADDRESS_MASK,3);
    vmm_free_table(p->root);
    if(p->page!=p->small_pages)kfree(p->page);
    memset(p,0,sizeof(*p));return 0;
}
static int process_query(uint64_t id,uint32_t owner,uint64_t address,uint64_t* physical,uint64_t* flags){
    process_space_t* p=process_find(id,owner);if(!p||!physical||!flags||!vmm_canonical(address))return -1;
    uint64_t current=p->root,effective_write=VMM_WRITE,effective_user=4,effective_nx=0;
    for(unsigned level=4;level;level--){uint64_t entry=vmm_table(current)[(address>>(12+9*(level-1)))&511];
        if(!(entry&VMM_PRESENT))return -1;effective_write&=entry;effective_user&=entry;effective_nx|=entry&VMM_NX;
        if(level==1||(entry&VMM_LARGE)){uint64_t mask=(UINT64_C(1)<<(12+9*(level-1)))-1;
            *physical=(entry&VMM_ADDRESS_MASK&~mask)|(address&mask);
            *flags=VMM_PRESENT|effective_write|effective_user|effective_nx;return 0;}
        current=entry&VMM_ADDRESS_MASK;
    }return -1;
}
static int process_copy(uint64_t id,uint32_t owner,uint64_t address,void* bytes,unsigned length,int write){
    process_space_t* p=process_find(id,owner);
    if(!p||(!bytes&&length)||address<PROCESS_USER_BASE||address>=PROCESS_USER_END||length>PROCESS_USER_END-address)
        return process_fail("Invalid user copy range or ownership");
    for(unsigned at=0;at<length;){process_page_t* page=process_page(p,address+at);
        if(!page||!(page->protection&(write?PROCESS_WRITE:PROCESS_READ)))return process_fail("User copy permission denied");
        unsigned chunk=4096-((address+at)&4095);if(chunk>length-at)chunk=length-at;at+=chunk;
    }
    for(unsigned at=0;at<length;){process_page_t* page=process_page(p,address+at);unsigned offset=(address+at)&4095;
        unsigned chunk=4096-offset;if(chunk>length-at)chunk=length-at;uint8_t* data=(uint8_t*)vmm_table(page->physical)+offset;
        if(write)memcpy(data,(uint8_t*)bytes+at,chunk);else memcpy((uint8_t*)bytes+at,data,chunk);at+=chunk;
    }return 0;
}
static int process_share(uint64_t source,uint64_t target,uint32_t owner,uint64_t from,uint64_t to,unsigned protection){
    process_space_t* a=process_find(source,owner),*b=process_find(target,owner);
    if(!a||!b||!process_address(from)||a->page_limit!=PROCESS_PAGES||b->page_limit!=PROCESS_PAGES)
        return process_fail("Shared page ownership denied");
    process_page_t* page=process_page(a,from);
    if(!page||(page->protection&(PROCESS_ANON|PROCESS_THREAD_STACK))||(protection&~page->protection))return process_fail("Shared page permission escalation denied");
    return process_map_physical(b,to,page->physical,protection);
}
static int process_send(uint64_t source,uint64_t target,uint32_t owner,const void* bytes,unsigned length){
    process_space_t* a=process_find(source,owner),*b=process_find(target,owner);
    if(!a||!b||!bytes||!length||length>PROCESS_MESSAGE_BYTES)return process_fail("Invalid IPC message or ownership");
    if(b->messages==PROCESS_MESSAGES)return process_fail("IPC receive queue is full");
    process_message_t* m=&b->message[b->messages++];
    memset(m,0,sizeof(*m));
    m->info.sender=a->id;m->info.length=length;memcpy(m->info.bytes,bytes,length);return 0;
}
static void process_pop_message(process_space_t* p){
    for(unsigned i=1;i<p->messages;i++)p->message[i-1]=p->message[i];
    memset(&p->message[--p->messages],0,sizeof(p->message[0]));
}
static int process_receive(uint64_t id,uint32_t owner,void* bytes,unsigned capacity,unsigned* length,uint64_t* sender){
    process_space_t* p=process_find(id,owner);if(!p||!bytes||!length||!sender)return process_fail("IPC ownership denied");
    if(!p->messages)return 1;
    if(p->message[0].page)return process_fail("IPC message contains a page");
    altos_user_ipc_message_t* m=&p->message[0].info;
    if(capacity<m->length)return process_fail("IPC destination is too small");
    *sender=m->sender;*length=m->length;memcpy(bytes,m->bytes,m->length);
    process_pop_message(p);return 0;
}
static uint16_t process_u16(const uint8_t* p){return p[0]|((uint16_t)p[1]<<8);}
static uint32_t process_u32(const uint8_t* p){return process_u16(p)|((uint32_t)process_u16(p+2)<<16);}
static uint64_t process_u64(const uint8_t* p){return process_u32(p)|((uint64_t)process_u32(p+4)<<32);}
/* Check the format without allocating a process, also used by ALTOSecurity. */
static const char* process_elf_headers_bounded(const uint8_t* file,unsigned size,unsigned maximum,
                                              uint64_t* offset,unsigned* count){
    if(!file||size<64||size>maximum||process_compare(file,"\177ELF",4)||file[4]!=2||file[5]!=1||file[6]!=1||
       process_u16(file+16)!=2||process_u16(file+18)!=62||process_u32(file+20)!=1||process_u16(file+52)!=64||process_u16(file+54)!=56)
        return "Require a bounded static ELF64 x86_64 executable";
    uint64_t ph=process_u64(file+32);unsigned entries=process_u16(file+56);
    if(!entries||entries>16||ph<64||ph>size||(uint64_t)entries*56>size-ph)
        return "Invalid ELF program header table";
    for(unsigned i=0;i<entries;i++){
        uint32_t type=process_u32(file+ph+(uint64_t)i*56);
        if(type==2||type==3)return "Dynamic ELF runtime is not implemented";
    }
    if(offset)*offset=ph;
    if(count)*count=entries;
    return NULL;
}
static const char* process_elf_headers(const uint8_t* file,unsigned size,uint64_t* offset,unsigned* count){
    return process_elf_headers_bounded(file,size,512u*1024u,offset,count);
}
static uint64_t process_load_elf_bounded(uint32_t owner,const uint8_t* file,unsigned size,
                                         unsigned maximum,unsigned page_limit,unsigned stack_pages){
    uint64_t ph;unsigned count;
    const char* error=process_elf_headers_bounded(file,size,maximum,&ph,&count);
    if(error){process_fail(error);return 0;}
    uint64_t entry=process_u64(file+24);
    uint64_t guard=PROCESS_USER_END-((uint64_t)stack_pages+1)*PAGE_SIZE;
    uint64_t id=process_create_bounded(owner,page_limit);if(!id)return 0;process_space_t* p=process_find(id,owner);int executable_entry=0;
    for(unsigned i=0;i<count;i++){
        const uint8_t* h=file+ph+(uint64_t)i*56;uint32_t type=process_u32(h),flags=process_u32(h+4);
        if(type!=1)continue;uint64_t offset=process_u64(h+8),address=process_u64(h+16),files=process_u64(h+32),memory=process_u64(h+40),align=process_u64(h+48);
        if(!memory)continue;
        if(files>memory||offset>size||files>size-offset||address<PROCESS_USER_BASE||address>=guard||
           memory>guard-address||(flags&~7u)||!(flags&4)||((flags&3)==3)||
           (align>1&&((align&(align-1))||((address-offset)&(align-1))))){process_fail("Invalid ELF segment range, alignment or permissions");goto fail;}
        unsigned protection=PROCESS_READ|((flags&2)?PROCESS_WRITE:0)|((flags&1)?PROCESS_EXEC:0);
        for(uint64_t at=address&~UINT64_C(4095);at<address+memory;at+=4096){
            if(process_map(id,owner,at,protection))goto fail;
            process_page_t* page=process_page(p,at);uint64_t begin=at>address?at:address,end=at+4096;
            if(end>address+files)end=address+files;
            if(end>begin)memcpy((uint8_t*)vmm_table(page->physical)+(begin-at),file+offset+(begin-address),end-begin);
        }
        if((flags&1)&&entry>=address&&entry<address+memory)executable_entry=1;
    }
    if(!executable_entry){process_fail("ELF entry is outside executable segments");goto fail;}
    for(unsigned i=0;i<stack_pages;i++)
        if(process_map(id,owner,PROCESS_USER_END-((uint64_t)i+1)*PAGE_SIZE,PROCESS_READ|PROCESS_WRITE))goto fail;
    p->entry=entry;p->stack=PROCESS_USER_END-16;return id;
fail:
    process_destroy(id,owner);return 0;
}
static uint64_t process_load_elf(uint32_t owner,const uint8_t* file,unsigned size){
    return process_load_elf_bounded(owner,file,size,512u*1024u,PROCESS_PAGES,8);
}
static int process_self_test(void){
    uint64_t before=pmm_free_pages,tables=vmm_table_pages,a=process_create(1),b=process_create(1);uint8_t out[8]={0};
    unsigned length=0;uint64_t sender=0;int failed=!a||!b;
    if(!failed){uint8_t data[4]={1,2,3,4};
        failed=process_map(a,1,PROCESS_USER_BASE,3)||process_map(b,1,PROCESS_USER_BASE,3)||
            process_copy(a,1,PROCESS_USER_BASE,data,4,1)||process_copy(b,1,PROCESS_USER_BASE,out,4,0)||out[0]||
            process_share(a,b,1,PROCESS_USER_BASE,PROCESS_USER_BASE+4096,PROCESS_READ)||
            process_copy(b,1,PROCESS_USER_BASE+4096,out,4,0)||process_compare(data,out,4)||
            process_send(a,b,1,data,4)||process_receive(b,1,out,sizeof(out),&length,&sender)||length!=4||sender!=a||process_compare(data,out,4);
    }
    if(a)process_destroy(a,1);if(b)process_destroy(b,1);
    return failed||before!=pmm_free_pages||tables!=vmm_table_pages?-1:0;
}
#endif
