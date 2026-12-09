#ifndef ALTOS_APP_PACKAGE_H
#define ALTOS_APP_PACKAGE_H

#include <stdint.h>

#define ALTOS_APP_HEADER_BYTES 48u
#define ALTOS_APP_MAX_ELF (512u * 1024u)
#define ALTOS_APP_TITLE_BYTES 32u

typedef struct {
    char title[ALTOS_APP_TITLE_BYTES];
    const uint8_t* elf;
    unsigned elf_size;
} altos_app_package;

static inline int altos_app_parse(const uint8_t* bytes, unsigned length, altos_app_package* result) {
    static const char signature[] = "ALTOSAPP";
    if (!bytes || !result || length < ALTOS_APP_HEADER_BYTES + 64 ||
        length > ALTOS_APP_HEADER_BYTES + ALTOS_APP_MAX_ELF) return -1;
    for (unsigned i=0; i<8; i++) if (bytes[i] != signature[i]) return -1;
    if (bytes[8] != 1 || bytes[9] || bytes[10] || bytes[11]) return -1;
    unsigned size = (unsigned)bytes[12] | (unsigned)bytes[13]<<8 |
                    (unsigned)bytes[14]<<16 | (unsigned)bytes[15]<<24;
    if (size != length - ALTOS_APP_HEADER_BYTES) return -1;
    unsigned title_size=0;
    while (title_size<ALTOS_APP_TITLE_BYTES && bytes[16+title_size]) {
        unsigned c=bytes[16+title_size];
        if (c<32 || c>126) return -1;
        title_size++;
    }
    if (!title_size || title_size==ALTOS_APP_TITLE_BYTES) return -1;
    for (unsigned i=title_size;i<ALTOS_APP_TITLE_BYTES;i++) if(bytes[16+i]) return -1;
    for (unsigned i=0;i<ALTOS_APP_TITLE_BYTES;i++) result->title[i]=(char)bytes[16+i];
    result->elf=bytes+ALTOS_APP_HEADER_BYTES;
    result->elf_size=size;
    return 0;
}

#endif
