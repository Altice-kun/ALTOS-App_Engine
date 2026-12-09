#ifndef ALTOS_NATIVE_TCP_H
#define ALTOS_NATIVE_TCP_H

#include "../include/altos_user_abi.h"

/* Bounded table of outbound TCP streams, each with independent windows and
 * retransmission state. The hardware loop owns packet output. Task-side
 * access is serialized with the pump and receive path. */
enum { NATIVE_TCP_RX_CAPACITY=8192, NATIVE_TCP_RETRY_TICKS=100,
       NATIVE_TCP_CONNECT_TICKS=800, NATIVE_TCP_CLOSE_TICKS=500,
       NATIVE_TCP_FIRST_PORT=61000 };
enum { TCP_IDLE, TCP_CONNECTING, TCP_OPEN, TCP_ERROR };
enum { TCP_FIN=1, TCP_SYN=2, TCP_RST=4, TCP_PSH=8, TCP_ACK=16 };

typedef struct {
    uint64_t handle, process;
    uint32_t owner, source, target, send_next, send_acked, receive_next;
    uint16_t local_port, remote_port, peer_window, mss;
    unsigned state, rx_head, rx_size, tx_size, tx_sent, retries;
    int error, peer_fin, ack_pending, closing, fin_sent, fin_acked, aborting;
    uint64_t retry_due, connect_due, close_due, queue_due;
    uint8_t receive[NATIVE_TCP_RX_CAPACITY], transmit[ALTOS_USER_TCP_IO_MAX];
} native_tcp_stream_t;
static native_tcp_stream_t native_tcp_streams[ALTOS_USER_TCP_LIMIT];
static uint16_t native_tcp_last_port;
static uint64_t native_tcp_next_handle;

static int native_tcp_valid_target(uint32_t address) {
    unsigned first=address>>24;
    if(!first||first==127||first>=224||address==net_ip)return 0;
    uint32_t host_bits=~net_mask;
    uint32_t host=address&host_bits;
    return host_bits<3||(address&net_mask)!=(net_ip&net_mask)||(host&&host!=host_bits);
}

static int native_tcp_network_error(native_tcp_stream_t* stream) {
    if(!desktop_network_allowed(stream->target))return ALTOS_USER_EACCES;
    if(!net_ready||!net_link)return ALTOS_USER_ENETDOWN;
    return net_ip==stream->source?0:ALTOS_USER_ENETUNREACH;
}

static int native_tcp_packet(native_tcp_stream_t* stream, uint8_t flags,const uint8_t* data,unsigned length,uint32_t sequence) {
    uint16_t window=NATIVE_TCP_RX_CAPACITY-stream->rx_size;
    int result=net_tcp_emit(stream->target,stream->local_port,stream->remote_port,
                            sequence,stream->receive_next,flags,window,data,length);
    if(!result&&(flags&TCP_ACK))stream->ack_pending=0;
    return result;
}

static void native_tcp_fail(native_tcp_stream_t* stream, int error) {
    if(!stream->process){stream->state=TCP_IDLE;return;}
    stream->error=error;
    stream->state=TCP_ERROR;
}

static int64_t native_tcp_connect(uint64_t process,uint32_t owner,uint32_t address,
                                  uint16_t port,uint32_t sequence) {
    if(!net_ready||!net_link)return ALTOS_USER_ENETDOWN;
    if(!net_ip)return ALTOS_USER_ENETUNREACH;
    if(!native_tcp_valid_target(address)||!port)return ALTOS_USER_EINVAL;
    if(!desktop_network_allowed(address))return ALTOS_USER_EACCES;
    native_tcp_stream_t* stream=NULL;
    unsigned owned=0;
    for(unsigned i=0;i<ALTOS_USER_TCP_LIMIT;i++) {
        native_tcp_stream_t* candidate=&native_tcp_streams[i];
        if(candidate->state==TCP_IDLE) {
            if(!stream)stream=candidate;
        } else if(candidate->process==process&&candidate->owner==owner) {
            owned++;
        }
    }
    if(!stream||owned>=ALTOS_USER_TCP_PER_PROCESS)return ALTOS_USER_EBUSY;

    /* Skip ports still used by active or gracefully closing streams. Ports
     * cycle across the entire reserved range, not per table slot. */
    for(;;) {
        if(++native_tcp_last_port<NATIVE_TCP_FIRST_PORT)native_tcp_last_port=NATIVE_TCP_FIRST_PORT;
        unsigned i=0;
        while(i<ALTOS_USER_TCP_LIMIT &&
              (native_tcp_streams[i].state==TCP_IDLE||
               native_tcp_streams[i].local_port!=native_tcp_last_port))i++;
        if(i==ALTOS_USER_TCP_LIMIT)break;
    }
    if(native_tcp_next_handle==INT64_MAX)return ALTOS_USER_EBUSY;
    native_tcp_next_handle++;
    fs_zero(stream,sizeof(*stream));
    stream->handle=native_tcp_next_handle;
    stream->process=process;
    stream->owner=owner;
    stream->source=net_ip;
    stream->target=address;
    stream->local_port=native_tcp_last_port;
    stream->remote_port=port;
    stream->send_next=stream->send_acked=sequence;
    stream->retry_due=timer_ticks;
    stream->connect_due=timer_ticks+NATIVE_TCP_CONNECT_TICKS;
    stream->state=TCP_CONNECTING;
    return (int64_t)stream->handle;
}

static native_tcp_stream_t* native_tcp_lookup(uint64_t process,uint32_t owner,uint64_t handle) {
    for(unsigned i=0;i<ALTOS_USER_TCP_LIMIT;i++) {
        native_tcp_stream_t* stream=&native_tcp_streams[i];
        if(stream->state!=TCP_IDLE&&stream->process==process&&stream->owner==owner&&
           stream->handle==handle)return stream;
    }
    return NULL;
}

static uint16_t native_tcp_peer_mss(const uint8_t* packet,unsigned header) {
    unsigned pos=20;
    while(pos<header) {
        unsigned kind=packet[pos++];
        if(!kind)break;
        if(kind==1)continue;
        if(pos>=header)break;
        unsigned size=packet[pos++];
        if(size<2||size-2>header-pos)break;
        if(kind==2&&size==4) {
            uint16_t value=net_u16(packet+pos);
            if(value)return value>ALTOS_USER_TCP_IO_MAX?ALTOS_USER_TCP_IO_MAX:value;
            break;
        }
        pos+=size-2;
    }
    return 536;
}

static void native_tcp_ack_tx(native_tcp_stream_t* stream, uint32_t ack) {
    if(ack==stream->send_acked)return;
    unsigned progressed=ack-stream->send_acked;
    stream->send_acked=ack;
    if(stream->tx_sent) {
        if(progressed>=stream->tx_size)stream->tx_size=stream->tx_sent=0;
        else {
            stream->tx_size-=progressed;
            for(unsigned i=0;i<stream->tx_size;i++)
                stream->transmit[i]=stream->transmit[i+progressed];
        }
    }
    if(stream->fin_sent&&ack==stream->send_next)stream->fin_acked=1;
    stream->retries=0;
    stream->retry_due=timer_ticks+NATIVE_TCP_RETRY_TICKS;
}

/* Local ports 61000-65535 are reserved for the native stream. Match the remote
 * endpoint and validate regular TCP framing before touching any state. */
static int native_tcp_receive(uint32_t source,const uint8_t* packet,unsigned length) {
    if(length<20)return 0;
    uint16_t local_port=net_u16(packet+2);
    if(local_port<NATIVE_TCP_FIRST_PORT)return 0;
    native_tcp_stream_t* stream=NULL;
    for(unsigned i=0;i<ALTOS_USER_TCP_LIMIT;i++) {
        native_tcp_stream_t* candidate=&native_tcp_streams[i];
        if((candidate->state==TCP_CONNECTING||candidate->state==TCP_OPEN)&&
           candidate->local_port==local_port) {
            stream=candidate;
            break;
        }
    }
    if(!stream||stream->aborting||native_tcp_network_error(stream)||source!=stream->target||
       net_u16(packet)!=stream->remote_port)return 1;
    unsigned header=(packet[12]>>4)*4;
    uint32_t sum=(source>>16)+(source&65535)+(net_ip>>16)+(net_ip&65535)+6+length;
    if(header<20||header>length||net_checksum_seed(packet,length,sum)) {net_bad_packets++;return 1;}
    uint8_t flags=packet[13];
    uint32_t sequence=net_u32(packet+4),ack=net_u32(packet+8);
    if(stream->state==TCP_CONNECTING) {
        if(!stream->retries||!(flags&TCP_ACK)||ack!=stream->send_next)return 1;
        if(flags&TCP_RST){native_tcp_fail(stream, ALTOS_USER_ECONNREFUSED);return 1;}
        if(!(flags&TCP_SYN)||flags&TCP_FIN)return 1;
        stream->send_acked=ack;
        stream->receive_next=sequence+1;
        stream->peer_window=net_u16(packet+14);
        stream->mss=native_tcp_peer_mss(packet,header);
        stream->state=TCP_OPEN;
        stream->retries=0;
        stream->ack_pending=1;
        return 1;
    }
    if(flags&TCP_RST) {
        if(sequence==stream->receive_next)native_tcp_fail(stream, ALTOS_USER_ECONNRESET);
        else stream->ack_pending=1;
        return 1;
    }
    if(!(flags&TCP_ACK)||flags&TCP_SYN||sequence!=stream->receive_next||
       (int32_t)(ack-stream->send_acked)<0||(int32_t)(ack-stream->send_next)>0) {
        if(length>header||flags&(TCP_SYN|TCP_FIN))stream->ack_pending=1;
        return 1;
    }
    stream->peer_window=net_u16(packet+14);
    native_tcp_ack_tx(stream, ack);
    unsigned size=length-header;
    if(!size&&!(flags&TCP_FIN))return 1;
    stream->ack_pending=1;
    if(stream->peer_fin||size>NATIVE_TCP_RX_CAPACITY-stream->rx_size)return 1;
    unsigned tail=(stream->rx_head+stream->rx_size)%NATIVE_TCP_RX_CAPACITY;
    for(unsigned i=0;i<size;i++)stream->receive[(tail+i)%NATIVE_TCP_RX_CAPACITY]=packet[header+i];
    stream->rx_size+=size;
    stream->receive_next+=size;
    if(flags&TCP_FIN){stream->peer_fin=1;stream->receive_next++;}
    return 1;
}

static void native_tcp_pump_stream(native_tcp_stream_t* stream) {
    if(stream->state!=TCP_CONNECTING&&stream->state!=TCP_OPEN)return;
    int error=native_tcp_network_error(stream);
    if(error){native_tcp_fail(stream, error);return;}
    if(stream->aborting) {
        if(stream->state==TCP_OPEN)native_tcp_packet(stream, TCP_RST|TCP_ACK,0,0,stream->send_next);
        stream->state=TCP_IDLE;
        return;
    }
    uint64_t now=timer_ticks;
    if(stream->state==TCP_CONNECTING) {
        if(now>=stream->connect_due){native_tcp_fail(stream, ALTOS_USER_ETIMEDOUT);return;}
        if(now<stream->retry_due)return;
        uint32_t sequence=stream->retries?stream->send_next-1:stream->send_next;
        if(!native_tcp_packet(stream, TCP_SYN,0,0,sequence)) {
            if(!stream->retries)stream->send_next++;
            stream->retries++;
            stream->retry_due=now+NATIVE_TCP_RETRY_TICKS;
        } else stream->retry_due=now+10;
        return;
    }
    if(stream->closing&&now>=stream->close_due){stream->state=TCP_IDLE;return;}
    if(stream->ack_pending)native_tcp_packet(stream, TCP_ACK,0,0,stream->send_next);
    if(stream->fin_acked&&stream->peer_fin&&!stream->ack_pending) {
        stream->state=TCP_IDLE;
        return;
    }
    if(stream->tx_size) {
        if(!stream->tx_sent) {
            if(now>=stream->queue_due){native_tcp_fail(stream, ALTOS_USER_ETIMEDOUT);return;}
            if(now<stream->retry_due)return;
            if(stream->tx_size<=stream->peer_window&&
               !native_tcp_packet(stream, TCP_ACK|TCP_PSH,stream->transmit,stream->tx_size,stream->send_next)) {
                stream->send_next+=stream->tx_size;
                stream->tx_sent=1;
                stream->retry_due=now+NATIVE_TCP_RETRY_TICKS;
            } else stream->retry_due=now+10;
        } else if(now>=stream->retry_due) {
            if(++stream->retries>4){native_tcp_fail(stream, ALTOS_USER_ETIMEDOUT);return;}
            native_tcp_packet(stream, TCP_ACK|TCP_PSH,stream->transmit,stream->tx_size,stream->send_acked);
            stream->retry_due=now+NATIVE_TCP_RETRY_TICKS;
        }
        return;
    }
    if(!stream->closing||stream->fin_acked)return;
    if(!stream->fin_sent) {
        if(!native_tcp_packet(stream, TCP_FIN|TCP_ACK,0,0,stream->send_next)) {
            stream->send_next++;
            stream->fin_sent=1;
            stream->retry_due=now+NATIVE_TCP_RETRY_TICKS;
        }
    } else if(now>=stream->retry_due) {
        native_tcp_packet(stream, TCP_FIN|TCP_ACK,0,0,stream->send_next-1);
        stream->retry_due=now+NATIVE_TCP_RETRY_TICKS;
    }
}

static void native_tcp_pump(void) {
    for(unsigned i=0;i<ALTOS_USER_TCP_LIMIT;i++)
        native_tcp_pump_stream(&native_tcp_streams[i]);
}

static void native_tcp_drop(native_tcp_stream_t* stream,int graceful) {
    stream->process=0;
    if(stream->state!=TCP_OPEN){stream->state=TCP_IDLE;return;}
    if(!graceful){stream->aborting=1;return;}
    stream->closing=1;
    stream->close_due=timer_ticks+NATIVE_TCP_CLOSE_TICKS;
}

static void native_tcp_release(uint64_t process,uint32_t owner) {
    for(unsigned i=0;i<ALTOS_USER_TCP_LIMIT;i++) {
        native_tcp_stream_t* stream=&native_tcp_streams[i];
        if(stream->state!=TCP_IDLE&&stream->process==process&&stream->owner==owner)
            native_tcp_drop(stream,0);
    }
}

static void native_tcp_release_all(void) {
    for(unsigned i=0;i<ALTOS_USER_TCP_LIMIT;i++)
        if(native_tcp_streams[i].state!=TCP_IDLE)
            native_tcp_drop(&native_tcp_streams[i],0);
}

#endif
