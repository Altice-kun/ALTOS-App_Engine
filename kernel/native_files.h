#ifndef ALTOS_NATIVE_FILES_H
#define ALTOS_NATIVE_FILES_H

/* Snapshot read-only profile files behind per-process descriptors. This uses
 * ALTOS's FAT data volume and shares no descriptors with other processes. */
enum {
    NATIVE_FILE_LIMIT = 4,
    NATIVE_FILE_MAX_BYTES = 64 * 1024,
    NATIVE_FILE_READ_MAX_BYTES = 4096
};

typedef struct {
    uint8_t* bytes;
    uint32_t size;
} native_file_t;

static native_file_t native_file_slots[PROCESS_LIMIT][NATIVE_FILE_LIMIT];

static void native_file_drop(native_file_t* file) {
    kfree(file->bytes);
    file->bytes = NULL;
    file->size = 0;
}

/* Reaping owns cleanup even if the account signed out or the ELF faulted. */
static void native_files_release(uint64_t process, uint32_t owner) {
    process_space_t* space = process_find(process, owner);
    if (!space) return;
    native_file_t* files = native_file_slots[space - process_spaces];
    for (unsigned i = 0; i < NATIVE_FILE_LIMIT; i++) native_file_drop(&files[i]);
}

static native_file_t* native_file_table(uint64_t process, uint32_t owner) {
    const account_user_t* user = accounts_current();
    if (!user || user->id != owner) return NULL;
    process_space_t* space = process_find(process, owner);
    return space ? native_file_slots[space - process_spaces] : NULL;
}

/* Reject path traversal lexically, before a disk lookup can reveal anything
 * about directories outside the current profile. Case and named-folder
 * aliases are resolved by the existing filesystem. */
static int native_file_path_valid(const char* path, unsigned length) {
    if (length < 2 || path[0] != '/') return 0;
    unsigned start = 1;
    for (unsigned i = 1; i <= length; i++) {
        if (i < length && path[i] != '/') {
            unsigned char c = path[i];
            if (c < 33 || c > 126 || c == '\\') return 0;
            continue;
        }
        unsigned component_length = i - start;
        if (!component_length ||
            (component_length == 1 && path[start] == '.') ||
            (component_length == 2 && path[start] == '.' && path[start + 1] == '.'))
            return 0;
        start = i + 1;
    }
    return 1;
}

static int native_file_snapshot(const char* path, const char* home, native_file_t* file) {
    char canonical[FS_PATH_MAX];
    if (fs_mount()) return ALTOS_USER_EIO;
    if (fs_normalize(path, canonical)) return ALTOS_USER_ENOENT;
    if (!fs_path_inside(canonical, home) || !strcmp(canonical, home) ||
        accounts_check_path(canonical, 0))
        return ALTOS_USER_EACCES;
    fs_location_t location;
    if (fs_find_file(canonical, &location)) return ALTOS_USER_ENOENT;
    uint32_t size = location.entry.file_size;
    if (size > NATIVE_FILE_MAX_BYTES) return ALTOS_USER_EFBIG;
    uint8_t* bytes = kmalloc(size ? size : 1);
    if (!bytes) return ALTOS_USER_ENOMEM;
    uint32_t actual_size;
    if (fs_read_file(canonical, bytes, size, &actual_size) || actual_size != size) {
        kfree(bytes);
        return ALTOS_USER_EIO;
    }
    *file = (native_file_t){bytes, size};
    return 0;
}

static int native_file_copy_path(uint64_t process, uint32_t owner, uint64_t address,
                                 uint64_t length, const char* home, int allow_home,
                                 char path[FS_PATH_MAX]) {
    if (!length || length >= FS_PATH_MAX) return ALTOS_USER_EINVAL;
    if (process_copy(process, owner, address, path, (unsigned)length, 0)) return ALTOS_USER_EFAULT;
    path[length] = '\0';
    if (!native_file_path_valid(path, (unsigned)length)) return ALTOS_USER_EINVAL;

    size_t home_length = fs_string_length(home);
    if (length < home_length || !fs_name_equals(path, home_length, home) ||
        (length == home_length ? !allow_home : path[home_length] != '/'))
        return ALTOS_USER_EACCES;
    return 0;
}

static int64_t native_file_open(uint64_t process, uint32_t owner, uint64_t address, uint64_t length) {
    native_file_t* files = native_file_table(process, owner);
    if (!files) return ALTOS_USER_EACCES;
    const char* home = accounts_current()->home;
    char path[FS_PATH_MAX];
    int rc = native_file_copy_path(process, owner, address, length, home, 0, path);
    if (rc) return rc;
    unsigned fd = 0;
    while (fd < NATIVE_FILE_LIMIT && files[fd].bytes) fd++;
    if (fd == NATIVE_FILE_LIMIT) return ALTOS_USER_EMFILE;

    /* The FAT operations and ATA PIO are serialized against other tasks.
     * Permit timer IRQs during this bounded filesystem snapshot so timing
     * and waiter expiry continue to be observed. */
    kernel_preempt_enter();
    const char* previous_fs_error = fs_error;
    uint64_t flags = irq_flags();
    irq_restore(flags | UINT64_C(0x200));
    int result = native_file_snapshot(path, home, &files[fd]);
    irq_restore(flags);
    fs_error = previous_fs_error;
    kernel_preempt_leave();
    return result ? result : (int64_t)fd + 1;
}

static int64_t native_file_path_info_mounted(const char* path, const char* home) {
    char canonical[FS_PATH_MAX];
    if (fs_mount()) return ALTOS_USER_EIO;
    if (fs_normalize(path, canonical)) return ALTOS_USER_ENOENT;
    if (!fs_path_inside(canonical, home) || accounts_check_path(canonical, 0))
        return ALTOS_USER_EACCES;
    uint32_t parent;
    uint8_t name[11];
    fs_location_t loc;
    if (fs_parent(canonical, &parent, name)) return ALTOS_USER_ENOENT;
    int found = fs_lookup(parent, name, &loc);
    if (found < 0) return ALTOS_USER_EIO;
    if (!found) return ALTOS_USER_ENOENT;
    if (loc.entry.attr & 0x10) return ALTOS_USER_PATH_INFO_DIR;
    return loc.entry.file_size;
}

static int64_t native_file_path_info(uint64_t process, uint32_t owner, uint64_t address,
                                    uint64_t length) {
    if (!native_file_table(process, owner)) return ALTOS_USER_EACCES;
    const char* home = accounts_current()->home;
    char path[FS_PATH_MAX];
    int rc = native_file_copy_path(process, owner, address, length, home, 1, path);
    if (rc) return rc;
    kernel_preempt_enter();
    const char* previous_fs_error = fs_error;
    uint64_t flags = irq_flags();
    irq_restore(flags | UINT64_C(0x200));
    int64_t result = native_file_path_info_mounted(path, home);
    irq_restore(flags);
    fs_error = previous_fs_error;
    kernel_preempt_leave();
    return result;
}

static native_file_t* native_file_lookup(native_file_t* files, uint64_t fd) {
    if (!fd || fd > NATIVE_FILE_LIMIT || !files[fd - 1].bytes) return NULL;
    return &files[fd - 1];
}

static int64_t native_file_pread(uint64_t process, uint32_t owner, uint64_t fd,
                                uint64_t destination, uint64_t count, uint64_t offset) {
    native_file_t* files = native_file_table(process, owner);
    if (!files) return ALTOS_USER_EACCES;
    native_file_t* file = native_file_lookup(files, fd);
    if (!file) return ALTOS_USER_EBADF;
    if (count > NATIVE_FILE_READ_MAX_BYTES || offset > INT64_MAX) return ALTOS_USER_EINVAL;
    if (!count || offset >= file->size) return 0;
    unsigned bytes = file->size - (unsigned)offset;
    if (count < bytes) bytes = (unsigned)count;
    if (process_copy(process, owner, destination, file->bytes + offset, bytes, 1))
        return ALTOS_USER_EFAULT;
    return bytes;
}

static int64_t native_file_size(uint64_t process, uint32_t owner, uint64_t fd) {
    native_file_t* files = native_file_table(process, owner);
    if (!files) return ALTOS_USER_EACCES;
    native_file_t* file = native_file_lookup(files, fd);
    return file ? (int64_t)file->size : ALTOS_USER_EBADF;
}

static int64_t native_file_close(uint64_t process, uint32_t owner, uint64_t fd) {
    native_file_t* files = native_file_table(process, owner);
    if (!files) return ALTOS_USER_EACCES;
    native_file_t* file = native_file_lookup(files, fd);
    if (!file) return ALTOS_USER_EBADF;
    native_file_drop(file);
    return 0;
}

#endif
