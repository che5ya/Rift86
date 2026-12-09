#ifndef RIFT86_WINDOW_TOOLBAR_H
#define RIFT86_WINDOW_TOOLBAR_H

#include "window_internal.h"
#include <stdbool.h>

int r86_toolbar_copy_text(R86Window *w, uint32_t va, uint16_t **out, uint32_t *value);
int r86_toolbar_button_info(R86Window *w, const uint32_t *a, bool set, uint32_t *value);
int r86_toolbar_button_text(R86Window *w, const uint32_t *a, uint32_t *value);

#ifndef _WIN32
int r86_toolbar_find(const R86Window *w, uint32_t key, bool by_index);
uint16_t r86_toolbar_width(const R86Window *w, unsigned index);
#endif
#endif
