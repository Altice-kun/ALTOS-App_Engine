#ifndef ALTOS_NATIVE_IPC_TRANSPORT_H
#define ALTOS_NATIVE_IPC_TRANSPORT_H

#include "syscall.h"

/* Packet transport for positive-length binary messages. The kernel supplies
 * sender and authenticates the profile. The receiver may also validate the
 * expected peer ID before decoding the packet. One receive thread per process
 * is required: receive of inline vs. mapped data is two syscalls. This is
 * not Gecko's socket or IPDL port and does not transfer OS handles. */
typedef struct {
    altos_user_ipc_message_t info;
    uintptr_t mapping;
} altos_ipc_packet_t;

static inline int64_t altos_ipc_send(uint64_t peer, const void* bytes, unsigned size) {
    if (!size || size > ALTOS_USER_PAGE_SIZE) return ALTOS_USER_EINVAL;
    return altos_user_call4(size <= ALTOS_USER_IPC_BYTES ? ALTOS_USER_IPC_SEND :
                           ALTOS_USER_IPC_SEND_PAGE, peer, (uintptr_t)bytes, size, 0);
}

static inline int64_t altos_ipc_wait(unsigned timeout_ticks) {
    return altos_user_call(ALTOS_USER_IPC_WAIT, timeout_ticks, 0);
}

/* Initialize packet with {0}. Release a mapped packet before taking another.
 * Bytes are read-only and valid until release or reuse of the packet. */
static inline int64_t altos_ipc_take(altos_ipc_packet_t* packet) {
    if (packet->mapping) return ALTOS_USER_EBUSY;
    int64_t size = altos_user_call(ALTOS_USER_IPC_RECV, (uintptr_t)&packet->info, 0);
    if (size != ALTOS_USER_ENOMSG) return size;
    int64_t address = altos_user_call(ALTOS_USER_IPC_RECV_PAGE, (uintptr_t)&packet->info, 0);
    if (address < 0) return address;
    packet->mapping = (uintptr_t)address;
    return packet->info.length;
}

static inline const uint8_t* altos_ipc_data(const altos_ipc_packet_t* packet) {
    return packet->mapping ? (const uint8_t*)packet->mapping : packet->info.bytes;
}

static inline int64_t altos_ipc_release(altos_ipc_packet_t* packet) {
    if (!packet->mapping) return 0;
    int64_t result = altos_user_call(ALTOS_USER_UNMAP_ANON, packet->mapping, 1);
    if (!result) packet->mapping = 0;
    return result;
}

#endif
