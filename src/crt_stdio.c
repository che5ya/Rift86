#include "crt_internal.h"
#include "platform_handles.h"

#include <stdio.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

static FILE *standard_stream(int fd)
{
    if (fd == 0) return stdin;
    if (fd == 1) return stdout;
    if (fd == 2) return stderr;
    return NULL;
}

static int descriptor(const R86CrtCall *call, uint32_t stream)
{
    uint32_t base = call->bridge->process->crt + R86_CRT_IOB;
    uint32_t offset = stream - base;
    if (offset >= 3 * R86_CRT_FILE_BYTES || offset % R86_CRT_FILE_BYTES)
        return -1;
    return (int)(offset / R86_CRT_FILE_BYTES);
}

static void set_flag(R86CrtCall *call, uint32_t stream, uint32_t flag)
{
    uint8_t *p = r86_process_span(call->bridge->process, stream + 12, 4, 1);
    if (p)
        r86_put_u32(p, pe_u32(p) | flag);
}

static int write_char(int c, FILE *stream)
{
#ifndef _WIN32
    if (c == '\n' && fputc('\r', stream) == EOF)
        return EOF;
#endif
    return fputc(c, stream);
}

static int read_char(void)
{
    int c = fgetc(stdin);
#ifndef _WIN32
    if (c == 0x1a)
        return EOF;
    if (c == '\r') {
        int next = fgetc(stdin);
        if (next == '\n') return '\n';
        if (next != EOF) ungetc(next, stdin);
    }
#endif
    return c;
}

static int text_io(R86CrtCall *call, FILE *stream, int fd)
{
    uint32_t va = call->args[call->op == CRT_FGETC ? 0 : 1];
    int result = EOF;
    if (fd == 0 && call->op == CRT_FGETC) {
        const uint8_t *flags = r86_process_span(call->bridge->process, va + 12, 4, 0);
        if (flags && !(pe_u32(flags) & 0x10))
            result = read_char();
        if (result == EOF) set_flag(call, va, ferror(stream) ? 0x20 : 0x10);
    } else if (call->op == CRT_FPUTC && fd != 0) {
        result = write_char((uint8_t)call->args[0], stream);
    } else if (call->op == CRT_FPUTS && fd != 0) {
        size_t bytes;
        const uint8_t *text = r86_crt_text(call, call->args[0], 1, &bytes);
        if (!text) return -1;
        result = 0;
        for (size_t i = 0; i < bytes; ++i) {
            if (write_char(text[i], stream) == EOF) {
                result = EOF;
                break;
            }
        }
    }
    if (result == EOF && call->op != CRT_FGETC)
        set_flag(call, va, 0x20);
    *call->value = (uint32_t)result;
    return 1;
}

int r86_crt_stdio(R86CrtCall *call)
{
    uint32_t arg = call->args[0];
    if (call->op == CRT_OSFHANDLE) {
        static const uint32_t handles[] = {R86_STDIN_HANDLE, R86_STDOUT_HANDLE, R86_STDERR_HANDLE};
        *call->value = arg < 3 ? handles[arg] : UINT32_MAX;
        return 1;
    }
    if (call->op == CRT_ISATTY) {
#ifdef _WIN32
        *call->value = arg < 3 && _isatty((int)arg);
#else
        *call->value = arg < 3 && isatty((int)arg);
#endif
        return 1;
    }
    if (call->op == CRT_FFLUSH && !arg) {
        int first = fflush(stdout), second = fflush(stderr);
        *call->value = first == EOF || second == EOF ? UINT32_MAX : 0;
        return 1;
    }
    uint32_t va = call->op == CRT_FPUTS || call->op == CRT_FPUTC ? call->args[1] : arg;
    int fd = descriptor(call, va);
    FILE *stream = standard_stream(fd);
    if (!stream)
        return r86_crt_fault(call, va);
    if (call->op == CRT_FFLUSH) {
        *call->value = fd == 0 ? 0 : (uint32_t)fflush(stream);
        return 1;
    }
    return text_io(call, stream, fd);
}
