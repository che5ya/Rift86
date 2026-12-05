# Rift86 roadmap

**English (reference edition)** · [한국어](ROADMAP.ko.md) · [README](README.md)

The first target is the original Surface RT (Tegra 3, ARM32) running Windows RT 8.1 and already configured to run desktop software. The goal is broad compatibility with 32-bit x86 Windows desktop applications. The host runner maps an i386 PE32 file at its preferred guest address and calls its entry point with zero arguments through the Win86emu engine interface. The maintainer confirmed the first PE32 entry-point test at `22e719b` on Surface RT (Windows RT 8.1, 6.3.9600). The ARM32 runner printed `42` for `return42.exe` and exited with status `0`. At `d6399e0`, the device wrote the expected 15 bytes and preserved them on the second run. The runner printed `1` then `0` and exited successfully each time. On Windows Server 2022 x64 under WOW64, the same x86 fixture preserved the same bytes and exited with `1` both times. Milestone 2 awaits an on-device rerun with the corrected `CloseHandle` behavior. [File test results](README.md#testing-win32-file-calls) Surface 2, Windows RT 8.0 and Windows 10 ARM32 build 15035 are candidates for later testing once the same workflows can be repeated on those configurations.

Development starts from mamaich’s Win86emu and the code in upstream PR #2. The PE loader, Win32 bridge, callbacks and PR changes are reviewed by file for their provenance and their dependencies on the engines being replaced. Track the upstream revisions, terms and disposition of each component in the [provenance inventory](PROVENANCE.md).

## Milestones and completion criteria

| Milestone | Implementation | What demonstrates completion |
| --- | --- | --- |
| 1. Run an x86 function | Start the replacement engine with the MOV, ADD and RET forms used by a function that adds two stack arguments. Implement the required instruction behavior from the IA-32 specification and extend coverage as guest programs require. Keep CPU state explicit so each invocation can be tested separately. | Run the same small, project-authored x86 functions natively and in the interpreter. For each input, compare the defined flags, registers, stack and affected memory. An unsupported instruction reports its address and bytes. |
| 2. Run a console executable on Surface RT | Build the ARM32 runtime and a 32-bit x86 PE test program separately. Connect the selected Win86emu PE loader and Win32 bridge to the replacement engine. Resolve the three named KERNEL32 file imports used by the host fixture, then run the same guest on the tablet. The file fixture uses the preferred image base. Add relocations when the next guest needs them. | On the device, the program writes a known byte sequence to a file and exits with the expected code. Check the bytes and exit code against native x86 Windows. Record the runtime commit, OS build and toolchain. |
| 3. Return from Windows into x86 code | Implement the guest calling conventions and per-thread state needed for a Win32 window procedure. Support a nested callback while an earlier guest call is active. | On the device, a small GUI test opens a window, receives a message, enters and returns from a nested callback, then closes. Verify the callback order, arguments, return values and stack balance. A two-thread test verifies that thread-local values stay separate. |
| 4. Expand application coverage | Run versioned desktop app workflows. Reduce each failure to a small test and identify whether the first failure occurs in the CPU, PE loader or Win32 bridge. Add features such as x87, exception handling, Unicode API calls or drawing as actual workflows require them. | Record at least one complete console workflow and one GUI workflow on Surface RT. Each compatibility fix has a reproducer and a rerun of the affected workflow. |
| 5. Measure and release | Profile the passing workloads on Tegra 3. Consider dynamic translation if CPU interpretation dominates measured runtime. Check which files enter the source and binary packages, including nested archives and configuration. | Publish the device results, installation and removal steps, package contents, checksums and known failures. Support performance claims with repeatable before-and-after measurements on the same hardware. Trace retained Win86emu and PR files to their notices and terms. Check that packages exclude DOSBox and Bochs code, tables, engine binaries and settings, and that the runtime executes without either engine DLL. |

## First application workflows

Select versions that run on the x86 Windows reference system. These are proposed tests.

| Candidate | Task on both systems | Pass condition |
| --- | --- | --- |
| 7-Zip command line (x86) | Archive a directory containing a Korean filename and a nested file, then extract to an empty directory. | Relative paths and file hashes match the input. Both operations return the expected exit code. |
| Notepad2 (x86) | Open a UTF-8 file containing Korean text, edit one line, save and reopen it. | Text displays correctly after reopening. The saved bytes match the reference result with the same encoding and line endings. |
| PuTTY (x86) | Connect to a tester-controlled SSH server with a test account, run a command with known output, then disconnect. | The terminal shows the expected output and closes the connection cleanly. Record client and server versions. |
| SumatraPDF (x86) | Open a shareable multipage PDF, navigate to a specified page, zoom and reopen the document. | Page count and reference text match. The zoomed page displays correctly and navigation still works after reopening. |

For each report, record the app version and hash, Rift86 commit, test input, expected and observed results, device model and OS build. Label host-only tests separately. Mark a device workflow **untested**, **blocked**, **partial** or **passed**. A pass covers the recorded workflow and configuration. Prioritize reproducible data corruption and failures shared by several applications.
