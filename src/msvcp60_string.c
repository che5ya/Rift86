/* Visual C++ 6 narrow basic_string on i386. The linked Notepad2 application
 * reads the data address at +4 and the length at +8 in inline code. Buffers
 * are independent and keep the VC6 reference-count byte before their text. */
#include "msvcp60_string.h"
#include "win86_adapter.h"
#include "pe_bytes.h"

#include <stdbool.h>
#include <string.h>

#define BUILTIN "?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@"
#define MEMBER BUILTIN "std@@"
typedef enum {
    DEFAULT_CTOR, TEXT_CTOR, SPAN_CTOR, COPY_CTOR, SLICE_CTOR, FILL_CTOR, DTOR,
    COPY, ASSIGN_TEXT, APPEND_TEXT, APPEND_CHAR, ERASE, INSERT, FIND, INDEX,
    NE_STRING, LESS_STRING, EQ_TEXT, NE_TEXT
} Operation;
static const struct { const char *name; unsigned argc; } exports[] = {
    [DEFAULT_CTOR] = {"??0" MEMBER "QAE@ABV?$allocator@D@1@@Z", 1},
    [TEXT_CTOR] = {"??0" MEMBER "QAE@PBDABV?$allocator@D@1@@Z", 2},
    [SPAN_CTOR] = {"??0" MEMBER "QAE@PBDIABV?$allocator@D@1@@Z", 3},
    [COPY_CTOR] = {"??0" MEMBER "QAE@ABV01@@Z", 1},
    [SLICE_CTOR] = {"??0" MEMBER "QAE@ABV01@IIABV?$allocator@D@1@@Z", 4},
    [FILL_CTOR] = {"??0" MEMBER "QAE@IDABV?$allocator@D@1@@Z", 3},
    [DTOR] = {"??1" MEMBER "QAE@XZ", 0},
    [COPY] = {"??4" MEMBER "QAEAAV01@ABV01@@Z", 1},
    [ASSIGN_TEXT] = {"??4" MEMBER "QAEAAV01@PBD@Z", 1},
    [APPEND_TEXT] = {"??Y" MEMBER "QAEAAV01@PBD@Z", 1},
    [APPEND_CHAR] = {"??Y" MEMBER "QAEAAV01@D@Z", 1},
    [ERASE] = {"?erase@" MEMBER "QAEAAV12@II@Z", 2},
    [INSERT] = {"?insert@" MEMBER "QAEAAV12@IPBDI@Z", 3},
    [FIND] = {"?find@" MEMBER "QBEIPBDI@Z", 2},
    [INDEX] = {"??A" MEMBER "QAEAADI@Z", 1},
    [NE_STRING] = {"??9std@@YA_NABV" BUILTIN "0@0@Z", 2},
    [LESS_STRING] = {"??Mstd@@YA_NABV" BUILTIN "0@0@Z", 2},
    [EQ_TEXT] = {"??8std@@YA_NABV" BUILTIN "0@PBD@Z", 2},
    [NE_TEXT] = {"??9std@@YA_NABV" BUILTIN "0@PBD@Z", 2}
};

typedef struct { const uint8_t *data; uint32_t size; } Text;
typedef struct {
    uint8_t *bytes;
    uint32_t address, data;
    Text text;
} String;
typedef struct {
    R86Process *process;
    Operation op;
    uint32_t a[4];
    uint32_t *value;
} Call;

static int fault(const Call *call, uint32_t address)
{
    *call->value = address;
    return -1;
}

static int read_text(const Call *call, uint32_t address, size_t n, Text *text)
{
    if (!n) { *text = (Text){0}; return 1; }
    size_t requested = n == SIZE_MAX ? 1 : n;
    const uint8_t *data = r86_process_span(call->process, address, requested, 0);
    if (!data) return fault(call, address);
    if (n == SIZE_MAX) {
        size_t limit = call->process->image->size - (address - call->process->image->base);
        const uint8_t *end = memchr(data, 0, limit);
        if (!end) return fault(call, address);
        n = (uint32_t)(end - data);
    }
    *text = (Text){data, (uint32_t)n};
    return 1;
}

static int read_string(const Call *call, uint32_t address, String *s, bool init)
{
    size_t bytes = 16;
    uint8_t *object = r86_process_span(call->process, address, bytes, 0);
    if (!object) return fault(call, address);
    *s = (String){.bytes = object, .address = address};
    if (init) return 1;
    uint32_t data = pe_u32(object + 4), length = pe_u32(object + 8), cap = pe_u32(object + 12);
    if (!data && !length && !cap) return 1;
    if (data < 2 || cap > UINT32_MAX - 2 || length > cap) return fault(call, data);
    const uint8_t *raw = r86_process_span(call->process, data - 1, (size_t)cap + 2, 0);
    if (!raw || raw[length + 1]) return fault(call, data);
    s->data = data;
    s->text = (Text){raw + 1, length};
    return 1;
}

static int release(const Call *c, const String *s)
{
    if (!s->data) return 1;
    if (s->text.data[-1] && s->text.data[-1] != 255) {
        uint8_t *refs = r86_process_span(c->process, s->data - 1, 1, 1);
        if (!refs) return fault(c, s->data - 1);
        --*refs;
        return 1;
    }
    return r86_process_free(c->process, s->data - 1) ? 1 : fault(c, s->data);
}

static int replace(const Call *c, String *s, Text cuts[3], bool fill)
{
    uint64_t sum = (uint64_t)cuts[0].size + cuts[1].size + cuts[2].size;
    if (sum > UINT32_MAX - 2) return fault(c, s->address);
    uint32_t size = (uint32_t)sum;
    uint32_t base = size ? r86_process_alloc(c->process, size + 2) : 0;
    if (size) {
        if (!base) return fault(c, s->address);
        uint8_t *out = r86_process_span(c->process, base, size + 2, 1);
        *out++ = 0; /* One owner, using the VC6 reference-count convention. */
        for (unsigned i = 0; i < 3; ++i) {
            if (!cuts[i].size) continue;
            if (fill && i == 1) memset(out, *cuts[i].data, cuts[i].size);
            else memcpy(out, cuts[i].data, cuts[i].size);
            out += cuts[i].size;
        }
        *out = 0;
    }
    if (release(c, s) < 0) {
        if (base) r86_process_free(c->process, base);
        return -1;
    }
    r86_put_u32(s->bytes + 4, base ? base + 1 : 0);
    r86_put_u32(s->bytes + 8, size);
    r86_put_u32(s->bytes + 12, size);
    *c->value = s->address;
    return 1;
}

static int construct(const Call *c, String *s)
{
    Text middle = {0};
    uint8_t fill = (uint8_t)c->a[1];
    switch (c->op) {
    case DEFAULT_CTOR: break;
    case COPY_CTOR: case SLICE_CTOR: {
        String other;
        if (read_string(c, c->a[0], &other, false) < 0) return -1;
        middle = other.text;
        if (c->op == SLICE_CTOR) {
            uint32_t pos = c->a[1];
            if (pos > middle.size) return fault(c, other.address);
            if (pos) middle.data += pos;
            middle.size -= pos;
            if (middle.size > c->a[2]) middle.size = c->a[2];
        }
        break;
    }
    case FILL_CTOR: middle = (Text){&fill, c->a[0]}; break;
    default:
        if (read_text(c, c->a[0], c->op == SPAN_CTOR ? c->a[1] : SIZE_MAX, &middle) < 0)
            return -1;
    }
    int result = replace(c, s, (Text[]){{0}, middle, {0}}, c->op == FILL_CTOR);
    if (result > 0) r86_put_u32(s->bytes, 0); /* The allocator has no state. */
    return result;
}

static int mutate(const Call *c, String *s)
{
    Text cuts[3] = {{0}};
    uint8_t ch = (uint8_t)c->a[0];
    switch (c->op) {
    case DTOR: return replace(c, s, cuts, false);
    case COPY: {
        String other;
        if (read_string(c, c->a[0], &other, false) < 0) return -1;
        if (s->address == other.address) { *c->value = s->address; return 1; }
        cuts[1] = other.text;
        break;
    }
    case APPEND_CHAR: cuts[0] = s->text; cuts[1] = (Text){&ch, 1}; break;
    case APPEND_TEXT: cuts[0] = s->text;
        /* fall through */
    case ASSIGN_TEXT:
        if (read_text(c, c->a[0], SIZE_MAX, &cuts[1]) < 0) return -1;
        break;
    default: {
        uint32_t pos = c->a[0], size = s->text.size;
        if (pos > size) return fault(c, s->address);
        uint32_t end = pos;
        if (c->op == ERASE) end += c->a[1] < size - pos ? c->a[1] : size - pos;
        if (c->op == INSERT && read_text(c, c->a[1], c->a[2], &cuts[1]) < 0)
            return -1;
        cuts[0] = (Text){s->text.data, pos};
        cuts[2] = (Text){end ? s->text.data + end : s->text.data, size - end};
        break;
    }
    }
    return replace(c, s, cuts, false);
}

static int compare(const Call *c, const String *left)
{
    Text right;
    if (c->op == EQ_TEXT || c->op == NE_TEXT) {
        if (read_text(c, c->a[1], SIZE_MAX, &right) < 0) return -1;
    } else {
        String other;
        if (read_string(c, c->a[1], &other, false) < 0) return -1;
        right = other.text;
    }
    size_t n = left->text.size < right.size ? left->text.size : right.size;
    int order = n ? memcmp(left->text.data, right.data, n) : 0;
    if (!order) order = (left->text.size > right.size) - (left->text.size < right.size);
    *c->value = c->op == LESS_STRING ? order < 0 : c->op == EQ_TEXT ? order == 0 : order != 0;
    return 1;
}

static int find(const Call *c, const String *s)
{
    Text needle;
    uint32_t start = c->a[1];
    if (read_text(c, c->a[0], SIZE_MAX, &needle) < 0) return -1;
    *c->value = UINT32_MAX;
    if (start > s->text.size || needle.size > s->text.size - start) return 1;
    for (uint32_t i = start; i <= s->text.size - needle.size; ++i) {
        if (!needle.size || !memcmp(s->text.data + i, needle.data, needle.size)) {
            *c->value = i;
            break;
        }
    }
    return 1;
}

int r86_msvcp60_string(R86Process *p, const char *name, uint32_t args_va,
                       uint32_t *argc, uint32_t *value)
{
    unsigned op = 0;
    while (op < sizeof exports / sizeof exports[0] && strcmp(name, exports[op].name)) ++op;
    if (op == sizeof exports / sizeof exports[0]) return 0;
    Call call = {.process = p, .op = (Operation)op, .value = value};
    unsigned words = exports[op].argc;
    const uint8_t *args = words ? r86_process_span(p, args_va, words * 4, 0) : NULL;
    if (*argc < words || (words && !args)) return fault(&call, args_va);
    for (unsigned i = 0; i < words; ++i) call.a[i] = pe_u32(args + i * 4);
    bool member = op < NE_STRING;
    *argc = member ? words : 0; /* thiscall callee and cdecl caller clean their stacks. */
    String s;
    if (read_string(&call, member ? r86_win86_import_ecx() : call.a[0], &s, op < DTOR) < 0)
        return -1;
    if (!member) return compare(&call, &s);
    if (op == FIND) return find(&call, &s);
    if (op == INDEX) {
        if (call.a[0] >= s.text.size) return fault(&call, s.address);
        *value = s.data + call.a[0];
        return 1;
    }
    if (!r86_process_span(p, s.address, 16, 1)) return fault(&call, s.address);
    return op < DTOR ? construct(&call, &s) : mutate(&call, &s);
}
