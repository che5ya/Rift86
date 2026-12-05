/*
 * Yet Another Code Translator (c) mamaich, 2011
 *
 * Engine call interface adapted from Win86emu's yact/inc/x86emul.h.
 * See PROVENANCE.md for the source revision and terms.
 */
#ifndef RIFT86_X86EMUL_H
#define RIFT86_X86EMUL_H

#ifdef _WIN32
#include <windows.h>
#define R86_CDECL __cdecl
#else
#include <stdint.h>
typedef int BOOL;
typedef uint32_t DWORD;
#define R86_CDECL
#endif

#ifndef EMU_EXPORT
#if defined(_WIN32) && defined(RIFT86_BUILD_DLL)
#define EMU_EXPORT __declspec(dllexport)
#else
#define EMU_EXPORT
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

EMU_EXPORT BOOL R86_CDECL EmuInitialize(void);
EMU_EXPORT DWORD R86_CDECL EmuExecute(DWORD Addr, int NParams, ...);

#ifdef __cplusplus
}
#endif
#endif
