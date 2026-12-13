/* Validate the documented DLGTEMPLATE and DLGTEMPLATEEX formats before USER32 reads them. */
#include "window_dialog_template.h"
#include "pe_bytes.h"

typedef struct {
    const uint8_t *data;
    size_t size, offset;
} Template;

static const uint8_t *take(Template *t, size_t count)
{
    if (count > t->size - t->offset) return NULL;
    const uint8_t *bytes = t->data + t->offset;
    t->offset += count;
    return bytes;
}

static int string(Template *t)
{
    const uint8_t *word;
    while ((word = take(t, 2)) != NULL)
        if (!pe_u16(word)) return 1;
    return 0;
}

static int zero_word(Template *t)
{
    const uint8_t *word = take(t, 2);
    return word && !pe_u16(word);
}

static int control_class(Template *t)
{
    static const char *const builtin[] = {"button", "edit", "static", "listbox", "scrollbar", "combobox"};
    const uint8_t *word = take(t, 2);
    if (!word) return 0;
    uint16_t first = pe_u16(word);
    if (first == 0xffff) {
        word = take(t, 2);
        return word && pe_u16(word) >= 0x80 && pe_u16(word) <= 0x85;
    }
    if (!first) return 0;
    size_t start = t->offset - 2;
    if (!string(t)) return 0;
    for (size_t i = 0; i < sizeof builtin / sizeof builtin[0]; ++i) {
        size_t at = start;
        const char *c = builtin[i];
        while (*c && at + 2 < t->offset) {
            uint16_t unit = pe_u16(t->data + at);
            if (unit >= 'A' && unit <= 'Z') unit += 'a' - 'A';
            if (unit != (uint8_t)*c) break;
            ++c;
            at += 2;
        }
        if (!*c && at == t->offset - 2) return 1;
    }
    return 0;
}

static int control(Template *t, int extended)
{
    if (!take(t, (4 - t->offset % 4) % 4) || !take(t, extended ? 24 : 18) || !control_class(t))
        return 0;
    /* The builtin controls used here have string titles and no creation data. */
    if (t->size - t->offset < 2 || pe_u16(t->data + t->offset) == 0xffff) return 0;
    return string(t) && zero_word(t);
}

int r86_dialog_template_valid(const uint8_t *data, size_t size)
{
    if (!data || size < 18 || size > 65536) return 0;
    int extended = pe_u16(data + 2) == 0xffff;
    Template t = {data, size, 0};
    if (!take(&t, extended ? 26 : 18) || (extended && pe_u16(data) != 1)) return 0;
    uint32_t style = pe_u32(data + (extended ? 12 : 0));
    uint16_t items = pe_u16(data + (extended ? 16 : 8));
    /* A standard dialog class and no native menu. Dialogs are modal top-level windows. */
    if (items > 48 || (style & UINT32_C(0x40000000)) ||
        !zero_word(&t) || !zero_word(&t) || !string(&t)) return 0;
    if ((style & 0x40) && (!take(&t, extended ? 6 : 2) || !string(&t))) return 0;
    for (unsigned i = 0; i < items; ++i)
        if (!control(&t, extended)) return 0;
    return 1;
}
