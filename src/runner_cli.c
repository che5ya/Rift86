#include "runner_cli.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <wchar.h>

/* Keep every command-line character from wmain, including Korean file names
 * when the host ANSI code page cannot represent them. */
int wmain(int argc, wchar_t **wide)
{
    char **argv = calloc((size_t)argc + 1, sizeof *argv);
    if (!argv) return 1;
    int i = 0, rc = 1;
    for (; i < argc; ++i) {
        int len = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], -1, NULL, 0, NULL, NULL);
        if (!len || !(argv[i] = malloc((size_t)len)) ||
            !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide[i], -1, argv[i], len, NULL, NULL))
            break;
    }
    if (i == argc) rc = r86_run_cli(argc, argv);
    for (i = 0; i < argc; ++i) free(argv[i]);
    free(argv);
    return rc;
}

FILE *r86_open_input(const char *path)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (!n) return NULL;
    wchar_t *wide = malloc((size_t)n * sizeof *wide);
    if (!wide) return NULL;
    FILE *f = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, n)
              ? _wfopen(wide, L"rb") : NULL;
    free(wide);
    return f;
}
#else
int main(int argc, char **argv) { return r86_run_cli(argc, argv); }
FILE *r86_open_input(const char *path) { return fopen(path, "rb"); }
#endif
