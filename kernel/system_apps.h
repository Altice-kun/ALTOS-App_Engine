#ifndef ALTOS_SYSTEM_APPS_H
#define ALTOS_SYSTEM_APPS_H
/* Register only direct child folders with exactly one eligible ALT/ELF entry.
 * Registration is metadata discovery, never execution. The native loader
 * rechecks the actual bytes and ALTOSecurity policy when the user launches. */
#define SYSTEM_APP_LIMIT 32
typedef struct {char title[ALTOS_APP_TITLE_BYTES];char path[FS_PATH_MAX];} system_app_entry_t;
static system_app_entry_t system_apps[SYSTEM_APP_LIMIT];
static unsigned system_app_count;
static uint64_t system_app_generation=~(uint64_t)0;
static int system_app_elf_header(const uint8_t* elf,unsigned size) {
    return size>=64 && elf[0]==0x7f && elf[1]=='E' && elf[2]=='L' && elf[3]=='F' &&
        elf[4]==2 && elf[5]==1 && elf[6]==1 && elf[16]==2 && elf[17]==0 &&
        elf[18]==62 && elf[19]==0;
}
static int system_app_candidate(const char* folder,const char* file,system_app_entry_t* entry) {
    char *p=entry->path;const char* prefix="/SYSAPPS/";
    for(;*prefix;)*p++=*prefix++;
    for(const char* q=folder;*q;)*p++=*q++;
    *p++='/';for(const char* q=file;*q;)*p++=*q++;*p=0;
    uint8_t header[ALTOS_APP_HEADER_BYTES+64];uint32_t total,copied;
    if(fs_read_prefix(entry->path,header,sizeof(header),&total,&copied))return -1;
    if(document_suffix(file,"ALT")) {
        if(copied<sizeof(header)||total>ALTOS_APP_HEADER_BYTES+ALTOS_APP_MAX_ELF)return -1;
        altos_app_package package;
        /* altos_app_parse reads only the fixed header and returns ELF pointer. */
        if(altos_app_parse(header,total,&package)||
           !system_app_elf_header(package.elf,package.elf_size))return -1;
        gui_copy(entry->title,package.title,sizeof(entry->title));
    } else {
        if(total>ALTOS_APP_MAX_ELF||!system_app_elf_header(header,copied))return -1;
        gui_copy(entry->title,folder,sizeof(entry->title));
    }
    return 0;
}
static int system_app_folder(const char* name,system_app_entry_t* entry) {
    char path[FS_PATH_MAX]="/SYSAPPS/";gui_copy(path+9,name,sizeof(path)-9);
    uint32_t dir,lba;fs_iterator_t it;uint8_t data[512];int next,found=0;
    if(fs_resolve_directory(path,&dir)||fs_iterator_init(&it,dir))return -1;
    while((next=fs_iterator_next(&it,&lba))>0) {
        if(read_sector_lba28(lba,data))return -1;
        for(unsigned i=0;i<16;i++) {
            const fat_dir_entry_t* e=&((const fat_dir_entry_t*)data)[i];
            if(!e->name[0])return found==1?0:-1;
            if(e->name[0]==0xE5||e->name[0]=='.'||(e->attr&(8|16)))continue;
            char file[13];fs_display_name(e->name,file);
            if(!native_app_file(file))continue;
            if(++found!=1||system_app_candidate(name,file,entry))return -1;
        }
    }
    return next<0||found!=1?-1:0;
}
static void system_apps_refresh(void) {
    if(!session_system_allowed()){system_app_count=0;system_app_generation=~(uint64_t)0;return;}
    if(system_app_generation==storage_generation)return;
    kernel_preempt_enter();
    const char* previous_error=fs_error;system_app_count=0;
    uint32_t dir,lba;fs_iterator_t it;uint8_t data[512];int next;
    if(!fs_mount()&&!fs_resolve_directory("/SYSAPPS",&dir)&&!fs_iterator_init(&it,dir)) {
        while((next=fs_iterator_next(&it,&lba))>0 && system_app_count<SYSTEM_APP_LIMIT) {
            if(read_sector_lba28(lba,data))break;
            for(unsigned i=0;i<16 && system_app_count<SYSTEM_APP_LIMIT;i++) {
                const fat_dir_entry_t* e=&((const fat_dir_entry_t*)data)[i];
                if(!e->name[0])goto done;
                if(e->name[0]==0xE5||e->name[0]=='.'||(e->attr&8)||!(e->attr&16))continue;
                char folder[13];fs_display_name(e->name,folder);
                if(!system_app_folder(folder,&system_apps[system_app_count]))system_app_count++;
            }
        }
    }
done:
    system_app_generation=storage_generation;fs_error=previous_error;
    kernel_preempt_leave();
}
static int system_app_matches(const gui_state_t* gui,unsigned slot) {
    if(!gui->query_len)return 1;
    const char* hay=system_apps[slot].title;
    for(unsigned i=0;hay[i];i++) {
        unsigned j=0;
        while(j<gui->query_len&&hay[i+j]) {
            char a=hay[i+j],b=gui->query[j];
            if(a>='A'&&a<='Z')a+=32;if(b>='A'&&b<='Z')b+=32;
            if(a!=b)break;j++;
        }
        if(j==gui->query_len)return 1;
    }
    return 0;
}
static unsigned gui_launch_result(gui_state_t* gui,int app) {
    if(app<0)return 0;
    if(app<APP_COUNT)return gui_launch(gui,app);
    unsigned slot=(unsigned)(app-APP_COUNT);
    if(slot>=system_app_count||!session_system_allowed())return 0;
    native_app_open(system_apps[slot].path);
    return gui_launch(gui,APP_NATIVE);
}
#endif
