# Building and running Rift86

[README](../README.md) · [한국어](guide.ko.md) · [Test results](test-results.md)

[Windows RT desktop launcher](#windows-rt-desktop-launcher) · [Running on Linux](#running-a-guest-pe32-file-on-linux) · [ARM32 cross-build](#cross-building-the-arm32-adapter)

App tests · [Combined usability kit](#three-application-usability-trial) · [7-Zip](#7-zip-2501-archive-workflow) · [Notepad2](#notepad2-4225-korean-editing-test) · [SumatraPDF](#sumatrapdf-312-viewing-trial)

For the NAS queue and the automated `return42` test, see [Remote checks on Surface RT](rt-lab.md).

## Windows RT desktop launcher

Open `Rift86.exe` in the extracted ARM32 launcher package. Select an installed 32-bit x86 executable with **Open executable**. The file's folder is the default working folder. **Recent runs** lets you repeat a run or change settings for the next run. A separate window shows incoming output and lets you stop an active program, copy output, or open the log's folder. Rift86 records each run in a separate file inside the program's log folder.

The launcher uses WinForms on .NET Framework 4.8. English is the initial language. Select Korean under **Preferences → General → Language**. Windows file dialogs follow the operating system language. Enable **Preferences → Advanced → Debug mode** for Rift86 diagnostics and optional per-thread instruction limits and tracing. The bundled Surface RT WinForms probe opened and handled its button on Windows RT 8.1 (ARM32, build 6.3.9600, .NET Framework release 528049).

On Windows with MSBuild and the .NET Framework 4.8 Developer Pack, run `msbuild launcher/Rift86.Launcher.csproj` and then `msbuild launcher/Rift86.Launcher.csproj /p:LauncherTests=true`. Build the ARM32 runtime with `make runner-arm`. From an environment containing both builds, use `python3 -B tests/package_launcher.py --output build/Rift86-SurfaceRT-Launcher.zip --revision <runtime-commit>`. The test ZIP contains an original file-writing guest and a rejected input. On Surface RT, run `run-test.cmd` to check the windows, run history, rerun and failure log. The report is `result.txt` beside the script.

### Three-application usability trial

Extract the usability kit and run `start-usability-test.cmd`. The kit includes the pinned standalone 7-Zip 25.01 and Notepad2 4.2.25 guests and prepares SumatraPDF 3.1.2 from the verified publisher ZIP. Follow `READ-ME.en.txt` to create and extract an archive, edit and reopen the text sample, and navigate and zoom the PDF through the launcher. Run `collect-results.cmd` after the trial to check the restored and saved bytes and record the PDF viewing result. [Test guide](../tests/launcher_usability.en.txt)

To assemble this kit from an existing ARM32 launcher ZIP, run `python3 -B tests/package_launcher_usability.py --help`. The packager verifies the launcher ZIP members and the pinned 7-Zip binary, notice and source archive and Notepad2 binary and notices. [Kit builder](../tests/package_launcher_usability.py)

For a prior trial, extract the standalone diagnostics ZIP into any folder and run `collect-existing-diagnostics.cmd`. It checks the saved launcher history for Notepad2 and SumatraPDF runs from the usability kits, including older extractions. Send `diagnostics.txt` from the collector's folder. The main `collect-results.cmd` report describes the kit it runs from.

In a usability kit that includes `sumatra-driver.exe`, run `check-sumatra-ui.cmd` to verify ordinary desktop controls. The trial opens File, advances and zooms via the toolbar and opens and cancels the file picker. It then clicks the toolbar's Open button, selects a second PDF inside the working folder and checks that the viewer renders its blue marker. After closing the second window, the driver verifies that the original still shows page 2. Run `check-sumatra-ui.cmd --options` to open Options independently, test cancelling a default zoom change and verify that applying it updates the selection. Use `check-sumatra-ui.cmd --performance` to record three restricted-mode passes with fresh settings and the previous timing inputs. `sumatra-ui-check.txt` records navigation and zoom command time, paint detection time and CPU time. Performance samples may share the operating system's file cache. [Hands-on guide](../tests/launcher_usability.en.txt) · [Trial script](../tests/launcher_usability_sumatra.cmd)

## Running a guest PE32 file on Linux

Build the command-line runner from the repository root and generate the small i386 test executable with Python 3:

```sh
make runner
python3 tests/test_pe_cli.py --write-fixture build/return42.exe
./build/rift86-run build/return42.exe
```

The expected output is `42`. The runner maps the headers and sections into a bounded guest byte buffer at the image's preferred virtual address. It checks that the entry lies in an executable section, then calls `EmuExecute(entry, 0)`. The interpreter reads `MOV EAX, 42` and `RET` from guest memory. The printed value comes from EAX. The loader accepts i386 PE32 console or GUI executables at their preferred guest base. It resolves the file and window calls described below by name. OLEAUT32 imports include `SysAllocString` (ordinal 2), `SysAllocStringLen` (ordinal 4), `SysFreeString` (6), `SysStringLen` (7), `VariantClear` (9) and `VariantCopy` (10). File size and mapped image size are each limited to 64 MiB. This test enters a guest function directly. The 7-Zip workflow below uses the separate `--process` entry path. Run `make test` for the PE file, adapter and CPU tests.

## Testing Win32 file calls

The `write-file.exe` fixture creates `rift86-output.bin` in the runner's current directory, writes 15 bytes, and closes the file. It imports `CreateFileW`, `WriteFile` and `CloseHandle` by name from KERNEL32.dll. To exercise the bridge on Linux, run `make test`. The tests compare the bytes on disk and check that `CREATE_NEW` preserves an existing file. For a manual run, generate the guest with `python3 -B tests/test_file_cli.py --write-fixture build/write-file.exe`, then run it with `build/rift86-run` from a writable directory where the output file does not yet exist.

For a Surface RT test, run `make device-file-test` with the ARM compiler described below. Extract `build/Rift86-SurfaceRT-file-test.zip` on the tablet and run `run-test.cmd` from the extracted package. Each invocation uses a fresh working directory. Collect `result.txt` from the top level of the extracted package. The script invokes the runner twice in that directory to test both file creation and the `CREATE_NEW` failure when the file already exists. After each invocation it compares the output file against these expected bytes:

```text
52 69 66 74 38 36 00 77 72 69 74 65 0D 0A FF
```

**Repeat the native comparison.** From the repository root, run `make windows-file-reference` with GNU Make and Python 3. Extract `build/Rift86-Windows-file-reference.zip` on a Windows 10 PC with an Intel x86 or x64 processor, such as a Surface Pro 1, and run `run-reference.cmd`. The script runs `write-file.exe` directly under Windows twice and records both process exit codes, standard output and byte comparisons. Upload `native-result.txt` from the top level of the extracted package to report the result.

## Testing nested window callbacks

The `window-callback.exe` guest registers a window class, creates one hidden `WS_POPUP` window and sends it `WM_APP + 1` using `SendMessageW`. Its window procedure sends `WM_APP + 2` to the same window before the first message returns. Both callbacks receive four 32-bit arguments and return with `RET 16`, which removes the arguments from the guest stack. After the outer call returns, the guest destroys the window and unregisters the class.

On Windows the runner uses USER32's `RegisterClassW`, `CreateWindowExW`, `SendMessageW`, `DestroyWindow` and `UnregisterClassW`. The bridge forwards same-thread application messages (`0x8000`–`0xbfff`) for the window it owns, passing WPARAM and LPARAM as 32-bit values. Windows handles system messages through the native default procedure. Linux uses a synchronous model to exercise guest callback order, arguments and stack restoration.

To repeat the test, use `make device-window-test` with the ARM toolchain below to build `build/Rift86-SurfaceRT-window-test.zip`. On Surface RT, extract the package, run `run-test.cmd` and return the top-level `result.txt`. The expected runner output is `42` with exit code `0`. For native x86 Windows comparison, extract the `build/Rift86-Windows-window-reference.zip` built by `make windows-window-reference`, run `run-reference.cmd` and collect its `result.txt`. The native guest should exit with code `42` and empty standard output.

## 7-Zip 25.01 archive workflow

Use the unmodified i386 `7za.exe` from the root of the official 7-Zip 25.01 Extra archive. Process mode passes the guest a command line and returns its exit code. For example, `build/rift86-run --trace --process /path/to/7za.exe i` runs its information command. The trace records PE loading, guest entry and calls to imported functions on standard error. [Release and input hashes](../tests/sevenzip_release.json)

```sh
make test-sevenzip-workflow SEVENZIP_DIR=/path/to/extra
```

The Linux test runs 7-Zip's information (`i`) and create (`a`) commands, then lists (`l`), tests (`t`) and extracts (`x`) the resulting archive. It checks the names and SHA-256 hashes of `한글.txt` and `nested/payload.bin`. A separate test always attempts to list, test and extract a 457-byte archive made with the official 25.01 Linux tool. Look in `build/sevenzip-workflow/trial-*/result.txt` for each command, exit code and outcome. The same directory contains the captured output and diagnostics. [Workflow test](../tests/test_sevenzip_workflow.py) · [Reference archive generator](../tests/fixtures/make_sevenzip_reference.py)

For Surface RT, extract the release's root `7za.exe` and `License.txt` to `SEVENZIP_DIR` and obtain the matching official source archive. [Official 7-Zip release](https://github.com/ip7z/7zip/releases/tag/25.01)

```sh
make device-sevenzip-test SEVENZIP_DIR=/path/to/extra SEVENZIP_SOURCE=/path/to/7z2501-src.tar.xz ARM_CC=/path/to/armv7-w64-mingw32-clang
```

Extract `build/Rift86-SurfaceRT-7zip-workflow.zip` on the tablet, run `run-test.cmd` and collect the top-level `result.txt`. The package checks seven controls (expected values `42` through `48`) before running the application.

To run the same x86 guest directly on Windows, use PowerShell from the repository root.

```powershell
./tests/sevenzip_reference.ps1 -SevenZipPath ./7za.exe -ExpectedSha256 26817725650583d99ca3e617a618dd75c0f71bd316b5761780b7361f5f824cad
```

## Notepad2 4.2.25 Korean editing test

The script first runs an i386 window control that checks nested callbacks and returns 42. It records this as `[window-control] PASS` and runs the editor even if the control fails. The driver opens `한글.txt` in a fresh directory, checks its text in Notepad2’s Scintilla editor, replaces `둘째 줄` with `수정한 줄`, and invokes Save. It checks the UTF-8 BOM, both CRLF line endings and every saved byte, closes the application and verifies the text in a fresh instance. The Windows reference workflow runs the same driver against native x86 Notepad2 and against the x64 Rift86 runner. [Test driver](../tests/notepad2_driver.c) · [Windows reference](../.github/workflows/windows-notepad2-reference.yml)

To build the device ZIP with the ARM32 toolchain, supply the pinned publisher archive or the pinned executable redistributed by TortoiseGit. Run the command for the file you have.

```sh
make device-notepad2-test NOTEPAD2_ARCHIVE=/path/to/notepad2_4.2.25_x86.zip
make device-notepad2-test NOTEPAD2_EXE=/path/to/Notepad2.exe
```

Extract `build/Rift86-SurfaceRT-Notepad2.zip` on Surface RT and run `run-test.cmd` from that folder. Keep the editor visible for the screen check. The script writes `result.txt` beside it. A full pass requires eleven `PASS` markers (window-control, cpp-string, crt-sort, open, interface, edit, undo, redo, save, close and reopen), `Notepad2 workflow: PASS`, a driver exit code of 0 and a byte-for-byte match for the saved file. If a stage stops, the report records the last completed stage and the driver or guest diagnostic. [Pinned download URLs and SHA-256 checksums](../tests/notepad2_release.json)

## SumatraPDF 3.1.2 viewing trial

Build the Surface RT ZIP with `make device-sumatra-test` using the ARM32 toolchain below. Extract `build/Rift86-SurfaceRT-SumatraPDF.zip` into a fresh directory and run `run-test.cmd` with a visible desktop. The script runs the controls before starting the original portable i386 SumatraPDF from the publisher. It downloads and verifies the pinned ZIP if `SumatraPDF-3.1.2.zip` is absent beside the script. Each run uses a fresh working directory and enables tabs in the viewer settings. Process mode defaults to 160 million instructions per guest thread for Windows GUI executables and 20 million for console executables. `--max-steps N` overrides the default. The driver uses the default and records wall-clock response times and process CPU time. Canvas checks poll every 250 ms, so the response timings include the detection delay.

The trial opens a generated PDF, checks that the last page is the third by its rendered marker, navigates to pages 2 and 3, checks that 200% zoom increases the rendered area of a colored marker, closes the viewer, and verifies page 1 again in a fresh process. See `result.txt` for each stage, the captured Rift86 trace and any skipped checks. [Test driver](../tests/sumatra_driver.c) · [Windows reference workflow](../.github/workflows/windows-sumatra-reference.yml)

## Building and testing the host adapter

The Linux tests use GNU Make, a C11 compiler and Python 3. The guest function reads two 32-bit stack arguments, adds them and returns. The checks include the result in EAX, the stack pointer after RET, the carry and zero flags for an addition that wraps to zero, and the guest address and opcode of an unsupported instruction. For a native comparison on Linux with 32-bit x86 execution support, run `make test-native`. The `test` target also exercises the exported Win86emu calls.

`make adapter` builds the Linux shared library `build/libx86_emu.so`. To call a guest function through its Win86emu entry points, use this sequence.

1. Call `EmuInitialize()`. Place the guest image in the first `image_size` bytes of a writable buffer. Leave room above it for nine DWORDs below the four-byte-aligned stack top.
2. On the calling thread, bind the buffer with `r86_win86_bind(base, bytes, size, image_size)` and check that it returns 1. Keep the buffer alive while bound. The guest sees a contiguous address range starting at `base`.
3. Pass the **guest address** of the function to `EmuExecute(entry, count, ...)`, followed by its argument count and zero to eight `DWORD` values. On a balanced return, the adapter restores the guest stack pointer and returns EAX. A zero result can also indicate failure. Check `r86_win86_last().result.status` on the same thread. A completed call reports `R86_RETURNED`.
4. Call `r86_win86_unbind()` on that thread before reusing or releasing the buffer. [Win86emu entry points](../src/x86emul.h) · [Memory binding and diagnostics](../src/win86_adapter.h)

## Cross-building the ARM32 adapter

Run `make adapter-arm` with `armv7-w64-mingw32-clang` on PATH, or set `ARM_CC` to its full path. Use GNU Make 4.3 or later. The target produces `build/x86_emu.dll` and its import library `build/libx86_emu.dll.a` for ARM callers. With the LLVM-MinGW 20261006 UCRT toolchain, the DLL was verified as PE32/ARMNT, with Windows subsystem version 6.3 and the exports `EmuInitialize` and `EmuExecute`. The DLL imports KERNEL32 and UCRT APIs. Use `make runner-arm` to link the ARM32 console runner `build/rift86-run.exe` to this DLL. At commit `22e719b`, the maintainer ran `rift86-run.exe return42.exe` on a Surface RT running Windows RT 8.1 (6.3.9600). The runner printed `42` and exited with status `0`. This guest uses no Win32 imports.

## Starting code and engine replacement

Rift86 starts from **mamaich’s Win86emu** and **satouhinata1’s unmerged PR #2**. Win86emu provides the starting code for PE loading, Win32 calls and callbacks. The PR adds instruction handlers, host tests and build changes. When incorporating a file from either revision, we record its origin, terms and dependencies. [Win86emu at 71c723f](https://github.com/MakiseKurisu/Win86emu/tree/71c723fcab44d5aae3b6b3c86c87154ad3c4abb5) · [PR #2](https://github.com/MakiseKurisu/Win86emu/pull/2) · [Provenance inventory](../PROVENANCE.md)

The upstream dispatcher loads DOSBox and Bochs engine DLLs. Rift86 will replace that execution path and exclude both engines’ code, tables, binaries and settings from its builds and releases. The replacement implements the x86 instructions applications need using published CPU specifications and native x86 results.

## License and contributions

The MIT License covers original Rift86 code and documentation. mamaich permits use of his Win86emu source with his copyright notice retained. Other contributors’ work retains its applicable terms. [mamaich’s source release discussion](https://xdaforums.com/t/beta-win86emu-running-x86-apps-on-winrt-devices.2095934/post-49948525) · [MIT License](../LICENSE) · [Contributor instructions](../AGENTS.md)
