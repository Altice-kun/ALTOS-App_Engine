.section .text.start,"ax",@progbits
.globl _start
.type _start,@function
_start:
    cld
    andq $-16,%rsp
    call main
    movl %eax,%edi
    movl $1,%eax
    int $0x82
    ud2
.size _start,.-_start
.section .note.GNU-stack,"",@progbits
