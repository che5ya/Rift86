/* Marshal the runner's UTF-8 arguments into an x86 argv and a Windows command line.
 * Quote backslashes before a quote and before the closing quote per the MS CRT rules. */
#include "process.h"

#include <stdlib.h>
#include <string.h>

static int next_utf8(const unsigned char **s, uint32_t *c)
{
    unsigned lead = *(*s)++;
    if (lead < 128) { *c = lead; return 1; }
    unsigned extra;
    if (lead >= 0xc2 && lead <= 0xdf) { extra = 1; *c = lead & 31; }
    else if (lead >= 0xe0 && lead <= 0xef) { extra = 2; *c = lead & 15; }
    else if (lead >= 0xf0 && lead <= 0xf4) { extra = 3; *c = lead & 7; }
    else return 0;
    for (unsigned i = 0; i < extra; ++i) {
        unsigned ch = **s;
        if ((ch & 0xc0) != 0x80) return 0;
        ++*s;
        *c = (*c << 6) | (ch & 63);
    }
    return !(extra == 2 && *c < 0x800) && !(extra == 3 && *c < 0x10000) &&
           !(*c >= 0xd800 && *c <= 0xdfff) && *c <= 0x10ffff;
}

static void put16(uint8_t **out, uint32_t ch)
{
    *(*out)++ = (uint8_t)ch;
    *(*out)++ = (uint8_t)(ch >> 8);
}

static uint32_t wide(R86Process *p, const char *text)
{
    size_t bytes = strlen(text) + 1;
    if (bytes > UINT32_MAX / 2) return 0;
    uint32_t address = r86_process_alloc(p, (uint32_t)bytes * 2);
    uint8_t *out = r86_process_span(p, address, bytes * 2, 1);
    if (!out) return 0;
    const unsigned char *s = (const unsigned char *)text;
    while (*s) {
        uint32_t c;
        if (!next_utf8(&s, &c)) return 0;
        if (c >= 0x10000) {
            c -= 0x10000;
            put16(&out, 0xd800 | (c >> 10));
            c = 0xdc00 | (c & 1023);
        }
        put16(&out, c);
    }
    put16(&out, 0);
    return address;
}

/* A host executable may live outside the mounted trial directory. Give the
 * loaded image a stable Windows module name without exposing its host path. */
static uint32_t module_name(R86Process *p, const char *host_path)
{
    const char *leaf = host_path;
    for (const char *s = host_path; *s; ++s)
        if (*s == '/' || *s == '\\') leaf = s + 1;
    if (!*leaf) return 0;
    size_t size = strlen(leaf) + 4;
    char *path = malloc(size);
    if (!path) return 0;
    memcpy(path, "R:\\", 3);
    memcpy(path + 3, leaf, size - 3);
    uint32_t result = wide(p, path);
    free(path);
    return result;
}

static char *quote(char *out, const char *s)
{
    *out++ = '"';
    while (*s) {
        size_t slashes = strspn(s, "\\");
        s += slashes;
        size_t n = (*s == '"' || !*s) ? slashes * 2 : slashes;
        memset(out, '\\', n);
        out += n;
        if (!*s) break;
        if (*s == '"') *out++ = '\\';
        *out++ = *s++;
    }
    *out++ = '"';
    return out;
}

int r86_process_init(R86Process *p, const R86PeImage *image, int argc, char **argv)
{
    if (!image->process_size || argc < 1 || argc > 32767) return 0;
    *p = (R86Process){.image = image, .crt = image->base + image->process_rva,
                      .argc = (uint32_t)argc};
    uint32_t array_size = ((uint32_t)argc + 2) * 4;
    p->argv = r86_process_alloc(p, array_size);
    uint8_t *array = r86_process_span(p, p->argv, array_size, 1);
    if (!array) return 0;
    memset(array, 0, array_size);
    p->envp = p->argv + array_size - 4; /* Explicit empty process environment. */
    size_t capacity = 1;
    for (int i = 0; i < argc; ++i) {
        size_t len = strlen(argv[i]) + 1;
        if (len > 131072 || capacity > 262144) return 0;
        uint32_t string = r86_process_alloc(p, (uint32_t)len);
        if (!string) return 0;
        memcpy(r86_process_span(p, string, len, 1), argv[i], len);
        r86_put_u32(array + 4 * i, string);
        capacity += 2 * len + 3;
    }
    char *line = malloc(capacity);
    if (!line) return 0;
    char *cursor = line;
    for (int i = 0; i < argc; ++i) {
        if (i) *cursor++ = ' ';
        cursor = quote(cursor, argv[i]);
    }
    *cursor = 0;
    p->command_line_w = wide(p, line);
    free(line);
    p->module_name_w = module_name(p, argv[0]);
    return p->module_name_w && p->command_line_w;
}
