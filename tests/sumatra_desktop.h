#ifndef RIFT86_SUMATRA_DESKTOP_H
#define RIFT86_SUMATRA_DESKTOP_H

enum { SUMATRA_OPEN = 400 };
int sumatra_file_menu(HWND frame);
int sumatra_cancel_file_open(HWND frame);
int sumatra_open_from_toolbar(HWND frame, const wchar_t *filename);
int sumatra_check_options(HWND frame);
int sumatra_toolbar_button(HWND frame, UINT command, const wchar_t *label, int click);

#endif
