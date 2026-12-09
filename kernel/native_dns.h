#ifndef ALTOS_NATIVE_DNS_H
#define ALTOS_NATIVE_DNS_H

enum { NATIVE_DNS_PACKETS = 3, NATIVE_DNS_ANSWERS = 64, NATIVE_DNS_PORT = 53 };
static struct {
    uint64_t id, process, expires, send_due;
    uint32_t owner, client, server;
    uint16_t transaction, local_port;
    unsigned sends, question_length;
    int status; /* Pending is EAGAIN; other values are terminal. */
    uint8_t query[12+259];
    altos_user_dns_result_t result;
} native_dns;
static uint64_t native_dns_next_id;

static unsigned native_dns_label_char(unsigned c) {
    if(c>='A'&&c<='Z')c+=32;
    return (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'?c:0;
}

static unsigned native_dns_question(const char* name,unsigned length,uint8_t out[259]) {
    if(!length)return 0;
    if(name[length-1]=='.')length--;
    unsigned pos=0, start=0;
    while(start<length) {
        unsigned end=start;
        while(end<length&&name[end]!='.')end++;
        if(end==start||end-start>63||name[start]=='-'||name[end-1]=='-')return 0;
        out[pos++]=(uint8_t)(end-start);
        for(unsigned i=start;i<end;i++) {
            unsigned c=native_dns_label_char((uint8_t)name[i]);
            if(!c)return 0;
            out[pos++]=(uint8_t)c;
        }
        start=end+1;
        if(start==length)return 0;
    }
    if(!pos)return 0;
    out[pos++]=0;
    net_put16(out+pos,1);net_put16(out+pos+2,1);
    return pos+4;
}

/* Compressed names point backward and expand to at most 255 wire octets. */
static int native_dns_name(const uint8_t* data,unsigned length,unsigned* position,
                           char out[ALTOS_USER_DNS_NAME_MAX+1]) {
    unsigned pos=*position,end=0,used=0;
    for(unsigned steps=0;steps<128&&pos<length;steps++) {
        unsigned label=data[pos++];
        if(!label) {
            out[used]=0;*position=end?end:pos;return 0;
        }
        if((label&0xc0)==0xc0) {
            if(pos==length)return -1;
            unsigned offset=((label&63)<<8)|data[pos++];
            if(offset<12||offset>=pos-2)return -1;
            if(!end)end=pos;
            pos=offset;
            continue;
        }
        if(label>63||label>length-pos||used+(used!=0)+label>ALTOS_USER_DNS_NAME_MAX)return -1;
        if(used)out[used++]='.';
        while(label--) {
            unsigned c=native_dns_label_char(data[pos++]);
            if(!c)return -1;
            out[used++]=(char)c;
        }
    }
    return -1;
}

static void native_dns_finish(int status) {
    native_dns.status=status;
    native_dns.expires=timer_ticks+500;
}

static void native_dns_release(uint64_t process,uint32_t owner) {
    if(native_dns.id&&native_dns.process==process&&native_dns.owner==owner)
        native_dns.id=0;
}

static int64_t native_dns_begin(uint64_t process,uint32_t owner,const char* name,unsigned length) {
    if(native_dns.id)return ALTOS_USER_EBUSY;
    if(!net_link||!net_ip||!net_dns)return ALTOS_USER_ENETDOWN;
    if(!desktop_network_allowed(net_dns))return ALTOS_USER_EACCES;
    unsigned size=native_dns_question(name,length,native_dns.query+12);
    if(!size)return ALTOS_USER_EINVAL;
    uint8_t seed[4];
    if(accounts_random(seed,sizeof(seed)))return ALTOS_USER_EIO;
    uint16_t local=49152u+(net_u16(seed+2)&16383u);
    if(local==53000)local=53001; /* Legacy desktop DNS uses 53000. */
    native_dns.transaction=net_u16(seed);
    native_dns.local_port=local;
    native_dns.process=process;
    native_dns.owner=owner;
    native_dns.server=net_dns;
    native_dns.client=net_ip;
    native_dns.status=ALTOS_USER_EAGAIN;
    native_dns.question_length=12+size;
    fs_zero(native_dns.query,12);
    net_put16(native_dns.query,native_dns.transaction);
    net_put16(native_dns.query+2,0x0100);
    net_put16(native_dns.query+4,1);
    native_dns.sends=0;
    native_dns.send_due=timer_ticks;
    native_dns.expires=timer_ticks+500;
    fs_zero(&native_dns.result,sizeof(native_dns.result));
    if(!++native_dns_next_id||native_dns_next_id>INT64_MAX)native_dns_next_id=1;
    return native_dns.id=native_dns_next_id;
}

static void native_dns_pump(void) {
    if(!native_dns.id)return;
    if(native_dns.status!=ALTOS_USER_EAGAIN) {
        if(timer_ticks>=native_dns.expires)native_dns.id=0;
        return;
    }
    if(!net_link||native_dns.client!=net_ip||native_dns.server!=net_dns) {
        native_dns_finish(ALTOS_USER_ENETDOWN);return;
    }
    if(!desktop_network_allowed(native_dns.server)) {
        native_dns_finish(ALTOS_USER_EACCES);return;
    }
    if(timer_ticks>=native_dns.expires) {
        native_dns_finish(ALTOS_USER_ETIMEDOUT);return;
    }
    if(timer_ticks<native_dns.send_due||native_dns.sends>=NATIVE_DNS_PACKETS)return;
    int sent=!net_udp(native_dns.server,native_dns.local_port,NATIVE_DNS_PORT,
                      native_dns.query,native_dns.question_length,0);
    native_dns.sends+=sent;
    native_dns.send_due=timer_ticks+(sent?100:10);
}

static void native_dns_receive(uint32_t source,uint32_t destination,uint16_t port,
                               const uint8_t* data,unsigned length) {
    if(!native_dns.id||!native_dns.sends||native_dns.status!=ALTOS_USER_EAGAIN||
       source!=native_dns.server||destination!=native_dns.client||port!=native_dns.local_port||
       length<12||length>512||net_u16(data)!=native_dns.transaction||net_u16(data+4)!=1)return;
    unsigned flags=net_u16(data+2),pos=12,qpos=12;
    char name[ALTOS_USER_DNS_NAME_MAX+1],owner[sizeof(name)],target[sizeof(name)];
    if((flags&0xf800)!=0x8000||native_dns_name(data,length,&pos,owner)||length-pos<4||
       net_u16(data+pos)!=1||net_u16(data+pos+2)!=1)return;
    if(native_dns_name(native_dns.query,native_dns.question_length,&qpos,name)||strcmp(name,owner))return;
    int rcode=flags&15;
    if((flags&0x0200)||rcode) {
        native_dns_finish(rcode==3&&!(flags&0x0200)?ALTOS_USER_ENOENT:ALTOS_USER_EIO);return;
    }
    unsigned count=net_u16(data+6);
    uint16_t answers[NATIVE_DNS_ANSWERS];
    if(count>NATIVE_DNS_ANSWERS)return;
    pos+=4;
    for(unsigned i=0;i<count;i++) {
        answers[i]=(uint16_t)pos;
        if(native_dns_name(data,length,&pos,owner)||length-pos<10)return;
        unsigned size=net_u16(data+pos+8);pos+=10;
        if(size>length-pos)return;
        pos+=size;
    }
    for(unsigned depth=0;depth<8;depth++) {
        int alias=0;
        altos_user_dns_result_t* result=&native_dns.result;
        result->count=0;
        for(unsigned i=0;i<count;i++) {
            pos=answers[i];
            if(native_dns_name(data,length,&pos,owner)||strcmp(name,owner)||net_u16(data+pos+2)!=1)continue;
            unsigned type=net_u16(data+pos),size=net_u16(data+pos+8);pos+=10;
            if(type==5) {
                unsigned end=pos+size;
                if(alias||native_dns_name(data,length,&pos,target)||pos!=end||!target[0])return;
                alias=1;
            }else if(type==1&&size==4&&result->count<ALTOS_USER_DNS_MAX_ADDRESSES) {
                uint32_t ip=net_u32(data+pos);
                unsigned n=0;while(n<result->count&&result->ipv4[n]!=ip)n++;
                if(n==result->count)result->ipv4[result->count++]=ip;
            }
        }
        if(!alias) {
            if(!result->count)native_dns_finish(ALTOS_USER_ENOENT);
            else {
                unsigned n=0;do{result->canonical[n]=name[n];}while(name[n++]);
                native_dns_finish(0);
            }
            return;
        }
        if(result->count||!strcmp(name,target))return;
        unsigned n=0;do{name[n]=target[n];}while(target[n++]);
    }
    native_dns_finish(ALTOS_USER_EIO);
}

#endif
