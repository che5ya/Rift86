#ifndef RIFT86_WINDOW_INPUT_POLICY_H
#define RIFT86_WINDOW_INPUT_POLICY_H

#include <stdbool.h>
#include <stdint.h>

enum { INPUT_NONE, INPUT_SCINTILLA, INPUT_NOTEPAD2, INPUT_SUMATRA_FRAME, INPUT_SUMATRA_CANVAS };

static bool same_name(const uint16_t *wide, const char *name)
{
    while (*name && *wide == (unsigned char)*name) { ++wide; ++name; }
    return !*name && !*wide;
}

static unsigned input_class(const uint16_t *name)
{
    if (same_name(name, "Scintilla")) return INPUT_SCINTILLA;
    if (same_name(name, "Notepad2") || same_name(name, "Notepad2U") ||
        same_name(name, "Notepad2B") || same_name(name, "Notepad2UB")) return INPUT_NOTEPAD2;
    if (same_name(name, "SUMATRA_PDF_FRAME")) return INPUT_SUMATRA_FRAME;
    if (same_name(name, "SUMATRA_PDF_CANVAS")) return INPUT_SUMATRA_CANVAS;
    return INPUT_NONE;
}

/* Scintilla 2.24 messages used by the driver have scalar arguments only. */
static bool editor_message(uint32_t message, uintptr_t wp, uintptr_t lp)
{
    if (message == 0x0102) return wp <= UINT16_MAX && lp == 1; /* WM_CHAR, one UTF-16 unit */
    if (lp) return false;
    switch (message) {
    case 2007: /* SCI_GETCHARAT */
    case 2024: /* SCI_GOTOLINE */
        return wp <= INT32_MAX;
    case 2011: /* SCI_REDO */
    case 2078: /* SCI_BEGINUNDOACTION */
    case 2079: /* SCI_ENDUNDOACTION */
    case 2176: /* SCI_UNDO */
    case 2006: /* SCI_GETLENGTH */
    case 2137: /* SCI_GETCODEPAGE */
    case 2143: /* SCI_GETSELECTIONSTART */
    case 2145: /* SCI_GETSELECTIONEND */
    case 2312: /* SCI_HOME */
    case 2315: /* SCI_LINEENDEXTEND */
        return !wp;
    default:
        return false;
    }
}

static bool main_message(uint32_t message, uintptr_t wp, uintptr_t lp)
{
    bool save = message == 0x0111 && wp == 40004; /* WM_COMMAND: IDM_FILESAVE */
    bool close = message == 0x0010 && wp == 0; /* WM_CLOSE */
    return !lp && (save || close);
}

static bool viewer_canvas_message(uint32_t message, uintptr_t wp, uintptr_t lp)
{
    if (message == 0x0f) return !wp && !lp; /* WM_PAINT */
    return message == 5 && wp <= 4 && (lp <= UINT32_MAX ||
                                      lp == (uintptr_t)(intptr_t)(int32_t)lp); /* WM_SIZE */
}

static bool viewer_frame_message(uint32_t message, uintptr_t wp, uintptr_t lp)
{
    return !lp && ((message == 0x10 && !wp) || (message == 0x111 && wp <= 0x1ffff));
}

#endif
