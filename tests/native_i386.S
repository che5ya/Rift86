#include "add_fixture.h"
.text
.globl _start
_start:
    andl $-16, %esp
    call compare_native
    movl %eax, %ebx
    movl $1, %eax                /* Linux i386 sys_exit */
    int $0x80

/* native_call(left, right, observation). Only the wrapper sets up the frame. */
.globl native_call
native_call:
    pushl %ebp
    movl %esp, %ebp
    pushl 12(%ebp)
    pushl 8(%ebp)
    leal -4(%esp), %ecx          /* ESP at the guest function entry */
    call .Ladd
    movl 16(%ebp), %edx
    movl %eax, 0(%edx)
    pushfl
    popl %eax
    movl %eax, 4(%edx)
    movl %esp, %eax
    subl %ecx, %eax
    movl %eax, 8(%edx)
    movl (%esp), %eax
    movl %eax, 12(%edx)
    movl 4(%esp), %eax
    movl %eax, 16(%edx)
    addl $8, %esp                /* cdecl caller discards both arguments */
    popl %ebp
    ret
.Ladd:
    .byte RIFT86_ADD_BYTES

.section .note.GNU-stack,"",@progbits
