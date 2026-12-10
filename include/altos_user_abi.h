#ifndef ALTOS_USER_ABI_H
#define ALTOS_USER_ABI_H

#include <stdint.h>

/* ALTOS x86-64 static ELF ABI v1. In user mode, use int 0x82 with RAX
 * as the call number, then RDI/RSI/RDX/R10 for arguments. RAX is
 * the return value. There is no host system call passthrough. */
#define ALTOS_USER_INTERRUPT 0x82
#define ALTOS_USER_VIRTUAL_BASE UINT64_C(0x8000000000)
#define ALTOS_USER_WRITE_MAX 128u
#define ALTOS_USER_TIMER_HZ 100u
#define ALTOS_USER_SLEEP_MAX_TICKS (300u * ALTOS_USER_TIMER_HZ)
#define ALTOS_USER_PAGE_SIZE 4096u
#define ALTOS_USER_RANDOM_MAX 256u
#define ALTOS_USER_TLS_KEYS 128u
#define ALTOS_USER_THREAD_STACK_PAGES 8u
#define ALTOS_USER_THREAD_STACK_MAX_PAGES 64u
enum {
    ALTOS_USER_EXIT = 1,
    ALTOS_USER_WRITE,
    ALTOS_USER_YIELD,
    ALTOS_USER_ID,
    ALTOS_USER_TICKS,
    ALTOS_USER_MONOTONIC_US,
    ALTOS_USER_WALL_US,
    ALTOS_USER_SLEEP_TICKS,
    ALTOS_USER_MAP_ANON,
    ALTOS_USER_UNMAP_ANON,
    ALTOS_USER_SET_FS_BASE,
    ALTOS_USER_GET_FS_BASE,
    ALTOS_USER_OPEN_RO,
    ALTOS_USER_PREAD,
    ALTOS_USER_CLOSE,
    ALTOS_USER_FILE_SIZE,
    ALTOS_USER_TCP_CONNECT,
    ALTOS_USER_TCP_SEND,
    ALTOS_USER_TCP_RECV,
    ALTOS_USER_TCP_POLL,
    ALTOS_USER_TCP_CLOSE,
    /* Enter per-process capability mode irreversibly. Existing handles stay valid. */
    ALTOS_USER_CAP_ENTER,
    ALTOS_USER_DNS_BEGIN,
    ALTOS_USER_DNS_READ,
    ALTOS_USER_IPC_SEND,
    ALTOS_USER_IPC_RECV,
    /* Same arguments and results as TCP_RECV, preserves unread bytes. */
    ALTOS_USER_TCP_PEEK,
    ALTOS_USER_IPC_WAIT,
    ALTOS_USER_IPC_SEND_PAGE,
    ALTOS_USER_IPC_RECV_PAGE,
    ALTOS_USER_GET_RANDOM, /* (writable buffer, bytes); EIO if entropy is unavailable. */
    ALTOS_USER_THREAD_CREATE, /* (entry, arg, FS base or 0, reserved=0); returns thread ID. */
    ALTOS_USER_THREAD_EXIT, /* (status); exits only a worker, not the initial thread. */
    ALTOS_USER_THREAD_TRY_JOIN, /* (thread ID); uint32 status or a negative error; consumes on success. */
    ALTOS_USER_THREAD_ID, /* Returns the caller's thread ID. ALTOS_USER_ID is still the process ID. */
    /* Process-private 32-bit futex. WAIT(address, expected, ticks, 0).
     * UINT64_MAX = no separate timeout beyond the process deadline;
     * 0 = no sleeping. Returns 0 on wake, EAGAIN for a changed value,
     * ETIMEDOUT on timeout, EFAULT if the writable mapping is removed. */
    ALTOS_USER_FUTEX_WAIT,
    /* WAKE(address, max_count): returns number of sleepers made ready. */
    ALTOS_USER_FUTEX_WAKE,
    /* Per-task opaque words; independent of FS base. Valid keys start at 0.
     * GET returns the stored word (initially zero); SET returns zero. */
    ALTOS_USER_TLS_GET,
    ALTOS_USER_TLS_SET,
    /* DETACH(id) discards the join result and reclaims the worker at exit.
     * WAIT(id) blocks until joinable, but does not remove the result. */
    ALTOS_USER_THREAD_DETACH,
    ALTOS_USER_THREAD_WAIT,
    /* (entry, arg, FS base or 0, stack bytes). Zero selects the old default;
     * nonzero requests round up to a page, bounded by STACK_MAX_PAGES. */
    ALTOS_USER_THREAD_CREATE_SIZED,
    /* (absolute profile path, byte length): low 32 bits size;
     * bit 32 marks a directory. Negative values are errors.
     * Like OPEN_RO, unavailable after CAP_ENTER. */
    ALTOS_USER_PATH_INFO,
    /* (ABI version): attach the built-in, ring-3 ALTRT shared API table. */
    ALTOS_USER_ALTRT_MAP = 90,
    /* (destination, capacity in bytes): copy the caller's profile path,
     * excluding NUL, and return its byte count. No partial copies. */
    ALTOS_USER_PROFILE_HOME = 91
};
#define ALTOS_USER_PATH_INFO_DIR (UINT64_C(1) << 32)
#define ALTOS_USER_EAGAIN (-11)
#define ALTOS_USER_ENOENT (-2)
#define ALTOS_USER_EINTR (-4)
#define ALTOS_USER_EIO (-5)
#define ALTOS_USER_EBADF (-9)
#define ALTOS_USER_ENOMEM (-12)
#define ALTOS_USER_EACCES (-13)
#define ALTOS_USER_EFAULT (-14)
#define ALTOS_USER_EBUSY (-16)
#define ALTOS_USER_EINVAL (-22)
#define ALTOS_USER_EMFILE (-24)
#define ALTOS_USER_EFBIG (-27)
#define ALTOS_USER_ENOSYS (-38)
#define ALTOS_USER_ENOMSG (-42)
#define ALTOS_USER_ENETDOWN (-100)
#define ALTOS_USER_ENETUNREACH (-101)
#define ALTOS_USER_ECONNRESET (-104)
#define ALTOS_USER_ENOTCONN (-107)
#define ALTOS_USER_ETIMEDOUT (-110)
#define ALTOS_USER_ECONNREFUSED (-111)

/* CONNECT accepts an IPv4 value in address order (10.0.2.2 is 0x0a000202)
 * and a port number, returning a process-scoped handle while the connection
 * progresses. EBUSY means no free slot or the process is at its limit.
 * SEND/RECV use (handle, buffer, length) and can complete a partial transfer.
 * A nonempty RECV returns zero after the peer closes and buffered data drains.
 * POLL returns flags, zero while waiting, or a negative network error. */
#define ALTOS_USER_TCP_IO_MAX 1200u
#define ALTOS_USER_TCP_LIMIT 8u
#define ALTOS_USER_TCP_PER_PROCESS 4u
enum {
    ALTOS_USER_TCP_READABLE = 1,
    ALTOS_USER_TCP_WRITABLE = 2,
    ALTOS_USER_TCP_HANGUP = 4,
    ALTOS_USER_TCP_CONNECTED = 8
};

/* DNS_BEGIN reads an ASCII host name (pointer, byte length) and returns
 * an owner-scoped handle. DNS_READ takes (handle, result pointer) and
 * consumes the completed lookup, or returns EAGAIN while waiting.
 * A null result pointer cancels the lookup. IPv4 words use address order. */
#define ALTOS_USER_DNS_NAME_MAX 253u
#define ALTOS_USER_DNS_MAX_ADDRESSES 8u
typedef struct {
    uint32_t count, ipv4[ALTOS_USER_DNS_MAX_ADDRESSES];
    char canonical[ALTOS_USER_DNS_NAME_MAX+1];
} altos_user_dns_result_t;

/* Nonblocking messages between live processes in the current profile.
 * SEND takes (process ID, byte pointer, length) and returns the length, or
 * EAGAIN for a full receiver queue. Receive takes a writable message pointer
 * and returns its payload length, or EAGAIN for an empty queue. The kernel
 * supplies the sender ID and zeroes unused fields. A failed copy preserves
 * the queue. WAIT takes a timeout in PIT ticks (0 = readiness query);
 * returns 1 for a readable inbox, 0 on timeout, or a negative error.
 * It does not dequeue or reserve messages. Its timeout is subject to the
 * calling task's time budget and ALTOS_USER_SLEEP_MAX_TICKS.
 * SEND_PAGE takes (process ID, byte pointer, length), with length 1..PAGE_SIZE.
 * It snapshots the bytes into an independent page and zeroes the unused tail.
 * RECV_PAGE takes a writable message pointer and returns a read-only, non-executable
 * mapping. Only sender/length are populated; release with UNMAP_ANON(address, 1).
 * Both types share a FIFO. Receiving the wrong type returns ENOMSG without
 * advancing; an empty FIFO returns EAGAIN. Errors leave the message pending.
 * CAP_ENTER disables both sends but permits waiting on and receiving from one's inbox. */
#define ALTOS_USER_IPC_BYTES 128u
#define ALTOS_USER_IPC_QUEUE 8u
typedef struct {
    uint64_t sender;
    uint32_t length;
    uint32_t reserved;
    uint8_t bytes[ALTOS_USER_IPC_BYTES];
} altos_user_ipc_message_t;

#endif
