/* Verify the account of an SMB connection without accessing its credentials. */
#include <windows.h>
#include <winnetwk.h>
#include <stdio.h>
#include <wchar.h>

int wmain(int argc, wchar_t **argv)
{
    if (argc != 2 || wcsncmp(argv[1], L"\\\\", 2) != 0 || !argv[1][2]) {
        return 64;
    }

    wchar_t user[512];
    DWORD length = sizeof(user) / sizeof(user[0]);
    DWORD status = WNetGetUserW(argv[1], user, &length);
    if (status != NO_ERROR) {
        printf("SMB account could not be verified (Windows error %lu).\n", (unsigned long)status);
        return 1;
    }

    const wchar_t *domain = wcsrchr(user, L'\\');
    const wchar_t *account = domain ? domain + 1 : user;
    return CompareStringOrdinal(account, -1, L"rift86-rt", -1, TRUE) == CSTR_EQUAL ? 0 : 2;
}
