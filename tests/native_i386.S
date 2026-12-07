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

/* Native reference for the absolute loads/stores and imported stdcall. */
.globl native_file_observe
native_file_observe:
    pushl %esi
    pushl %edi
    movl 12(%esp), %edi
    movl %esp, %esi
    pushfl
    popl 0(%edi)
    call native_file_code
    pushfl
    popl 4(%edi)
    movl %eax, 8(%edi)
    subl %esp, %esi
    movl %esi, 12(%edi)
    popl %edi
    popl %esi
    ret

/* The interpreter runs this linked instruction stream with its guest image
 * based at the same 32-bit VA, including the three absolute operands. */
.globl native_file_code, native_file_end
native_file_code:
    movl $0x11223344, %eax
    .byte 0x68
    .long 0xa1b2c3d4
    pushl %eax
    .byte 0xff, 0x15
    .long native_file_slot
    .byte 0xa3
    .long native_file_word
    movl $0, %eax
    .byte 0xa1
    .long native_file_word
    .byte 0xf2                 /* BND prefix, ignored with MPX disabled. */
    ret
native_file_end:

.Lfile_callee:
    movl 4(%esp), %eax
    movl %eax, native_file_args
    movl 8(%esp), %eax
    movl %eax, native_file_args+4
    movl $0x89abcdef, %eax
    ret $8

/* native_window_observe(hwnd,message,wparam,lparam,observation) */
.globl native_window_observe
native_window_observe:
    pushl %ebp
    movl %esp, %ebp
    pushl %esi
    pushl %edi
    movl 24(%ebp), %edi
    movl %esp, %esi
    pushl 20(%ebp)
    pushl 16(%ebp)
    pushl 12(%ebp)
    pushl 8(%ebp)
    pushfl
    popl 0(%edi)
    call native_window_code
    pushfl
    popl 4(%edi)
    movl %eax, 8(%edi)
    subl %esp, %esi              /* Callee owns all four argument words. */
    movl %esi, 12(%edi)
    popl %edi
    popl %esi
    popl %ebp
    ret

.globl native_window_code, native_window_end
native_window_code:
    movl 8(%esp), %eax
    cmpl $0x8001, %eax
    .byte 0xf2                 /* BND JNE, including both conditional paths. */
    jne .Lother_message
    movl 12(%esp), %eax
    addl 16(%esp), %eax
    .byte 0xf2                 /* BND JMP through the stdcall return path. */
    jmp .Lwindow_ret
.Lother_message:
    cmpl $0x205, %eax
    je .Lreturn_hwnd
    movl $0, %eax
    ret $16
.Lreturn_hwnd:
    movl 4(%esp), %eax
.Lwindow_ret:
    .byte 0xf2
    ret $16
native_window_end:

.data
.p2align 2
.globl native_file_slot, native_file_word, native_file_args
native_file_slot: .long .Lfile_callee
native_file_word: .long 0
native_file_args: .long 0, 0

.section .note.GNU-stack,"",@progbits
