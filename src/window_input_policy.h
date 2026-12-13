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

static bool packed_dword(uintptr_t value)
{
    return value <= UINT32_MAX || value == (uintptr_t)(intptr_t)(int32_t)value;
}

static bool size_message(uintptr_t wp, uintptr_t lp)
{
    return wp <= 4 && packed_dword(lp);
}

static bool key_message(uintptr_t wp, uintptr_t lp)
{
    return wp <= UINT16_MAX && packed_dword(lp) && (lp & UINT16_MAX);
}

/* Scintilla accepts paint, layout and input messages with scalar fields. */
static bool editor_message(uint32_t message, uintptr_t wp, uintptr_t lp)
{
    switch (message) {
    case 0x0005: return size_message(wp, lp); /* WM_SIZE */
    case 0x0007: case 0x0008: /* WM_SETFOCUS / WM_KILLFOCUS, peer stripped by the host. */
    case 0x000f: case 0x02a3: return !wp && !lp; /* WM_PAINT / WM_MOUSELEAVE */
    case 0x0100: case 0x0101: case 0x0102: case 0x0104: case 0x0105:
        return key_message(wp, lp);
    case 0x0200: case 0x0201: case 0x0202: case 0x0203: case 0x0204: case 0x0205:
        return wp <= UINT16_MAX && packed_dword(lp); /* Buttons and client coordinates. */
    case 0x020a:
        return packed_dword(wp) && packed_dword(lp); /* Wheel delta and screen coordinates. */
    case 0x0114: case 0x0115:
        return packed_dword(wp) && !lp; /* Scroll bars without a control HWND. */
    }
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
    if (message == 0x0005) return size_message(wp, lp);
    if (message == 0x0007 || message == 0x0010) return !wp && !lp;
    return message == 0x0111 && wp <= 0x1ffff && (wp & UINT16_MAX) && !lp;
}

static bool viewer_canvas_message(uint32_t message, uintptr_t wp, uintptr_t lp)
{
    switch (message) {
    case 0x0005: return size_message(wp, lp); /* WM_SIZE */
    case 0x000f: return !wp && !lp; /* WM_PAINT */
    case 0x0200: case 0x0201: case 0x0202: case 0x0203: /* Mouse move and left button. */
        return wp <= UINT16_MAX && packed_dword(lp);
    case 0x020a: case 0x020e: return packed_dword(wp) && packed_dword(lp); /* Wheel */
    case 0x0114: case 0x0115: return packed_dword(wp) && !lp; /* Window scrollbars */
    default: return false;
    }
}

static bool viewer_frame_message(uint32_t message, uintptr_t wp, uintptr_t lp)
{
    switch (message) {
    case 0x0005: return size_message(wp, lp); /* WM_SIZE */
    case 0x0010: return !wp && !lp; /* WM_CLOSE */
    case 0x0100: case 0x0101: case 0x0102: return key_message(wp, lp);
    case 0x0111: return wp <= 0x1ffff && !lp; /* Menu and accelerator commands */
    case 0x020a: case 0x020e: return packed_dword(wp) && packed_dword(lp);
    default: return false;
    }
}

#endif
