# Rift86

**English (reference edition)** · [한국어](README.ko.md)

Rift86 is a user-mode x86 emulator and Win32 compatibility runtime in development for legacy Windows desktop applications on ARM32 Windows, starting with Surface RT.

## What Rift86 aims to run

The first target is the original Surface RT (Tegra 3) running Windows RT 8.1, already configured to run third-party desktop software. The plan is to load a 32-bit x86 Windows executable, interpret its instructions, and pass supported Win32 calls to Windows RT. A guest Windows installation is unnecessary.

On Surface RT, x86 test programs have returned `42`, created and written a file, handled nested window messages, and read a value from a mapped PE resource. The standalone x86 edition of 7-Zip 25.01 also created and extracted an archive containing a Korean filename and a nested file on that device. Notepad2 4.2.25 also passed the Korean document workflow from opening through editing, saving and reopening. [Roadmap](ROADMAP.md)

## Windows RT desktop launcher

Open `Rift86.exe` in the extracted ARM32 launcher package. Select an installed 32-bit x86 executable with **Open executable**. The file's folder is the default working folder. **Recent runs** lets you repeat a run or change settings for the next run. A separate window shows incoming output and lets you stop an active program, copy output, or open the log's folder. Rift86 records each run in a separate file inside the program's log folder.

The launcher uses WinForms on .NET Framework 4.8. English is the initial language. Select Korean under **Preferences → General → Language**. Windows file dialogs follow the operating system language. Enable **Preferences → Advanced → Debug mode** for Rift86 diagnostics and optional per-thread instruction limits and tracing. The bundled Surface RT WinForms probe opened and handled its button on Windows RT 8.1 (ARM32, build 6.3.9600, .NET Framework release 528049).

On Windows with MSBuild and the .NET Framework 4.8 Developer Pack, run `msbuild launcher/Rift86.Launcher.csproj` and then `msbuild launcher/Rift86.Launcher.csproj /p:LauncherTests=true`. Build the ARM32 runtime with `make runner-arm`. From an environment containing both builds, use `python3 -B tests/package_launcher.py --output build/Rift86-SurfaceRT-Launcher.zip --revision <runtime-commit>`. The test ZIP contains an original file-writing guest and a rejected input. On Surface RT, run `run-test.cmd` to check the windows, run history, rerun and failure log. The report is `result.txt` beside the script.

The `7043baa` launcher kit using runtime `284057b` passed on Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600). Preferences, history persistence, launching again, a rejected executable, live output, program stop, and all four windows in English and Korean passed. The test exited with code 0.

### Three-application usability trial

Extract the usability kit and run `start-usability-test.cmd`. The kit includes the pinned standalone 7-Zip 25.01 and Notepad2 4.2.25 guests and prepares SumatraPDF 3.1.2 from the verified publisher ZIP. Follow `READ-ME.en.txt` to create and extract an archive, edit and reopen the text sample, and navigate and zoom the PDF through the launcher. Run `collect-results.cmd` after the trial to check the restored and saved bytes and record the PDF viewing result. [Test guide](tests/launcher_usability.en.txt)

To assemble this kit from an existing ARM32 launcher ZIP, run `python3 -B tests/package_launcher_usability.py --help`. The packager verifies the launcher ZIP members and the pinned 7-Zip binary, notice and source archive and Notepad2 binary and notices. [Kit builder](tests/package_launcher_usability.py)

On Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), the `ee37bab` usability kit passed 7-Zip creation and extraction with matching hashes. Notepad2 and SumatraPDF both exited with code 1. The first report recorded the exit codes and file outcomes. The revised collector includes the latest guest diagnostics, instruction limits and whether each run used the guide's arguments. It can also read existing trial history without launching the applications again.

For a prior trial, extract the standalone diagnostics ZIP into any folder and run `collect-existing-diagnostics.cmd`. It checks the saved launcher history for Notepad2 and SumatraPDF runs from the usability kits, including older extractions. Send `diagnostics.txt` from the collector's folder. The main `collect-results.cmd` report describes the kit it runs from.

The Linux host reproduced Notepad2's ordinary startup failure with `sample.txt` as its only argument. It reached the unimplemented `KERNEL32!SearchPathW` while looking for a settings file. The new bridge searches the guest mount, and the Linux process reaches the editor message loop with the same argument. The revised Windows editor driver opens the document with the editor's default options. [Path tests](tests/test_platform_bridge.c) · [Windows editor driver](tests/notepad2_driver.c)

On Surface RT, Notepad2 4.2.25 launched with the documented arguments and exited with code 0 on runtime `0067e23`. SumatraPDF 3.1.2 reached `USER32!SetParent` twice while moving its tab bar into the title bar. The window bridge now updates the native and guest parent relationships, and the automated viewing trial enables tabs to cover the configuration used by the launcher. [Window tests](tests/test_window_instances.c) · [Viewing trial](tests/sumatra_test.cmd)

With tabs enabled, SumatraPDF 3.1.2 passed all seven viewing steps on Windows x64 under runtime `2af088e` and on native x86. Both routes opened the three-page sample, navigated and zoomed to 200%, then closed and reopened it. [Windows viewing results](https://github.com/che5ya/Rift86/actions/runs/48781717420/job/149971568026)

On Surface RT (Windows RT 8.1, ARM32, build 6.3.9600), the `922d4cd` tabbed SumatraPDF 3.1.2 kit passed all 55 controls, opened the document, rendered all three pages and zoomed to 200%. The driver stopped the viewer five seconds after requesting closure and skipped reopening. The updated driver allows up to 45 seconds for normal shutdown. The report records when the driver posts `WM_CLOSE`, when the guest reads and handles it, and the viewer exit code and elapsed time. [Viewing trial](tests/sumatra_driver.c)

The tabbed `4210fe1` SumatraPDF 3.1.2 trial on that Surface RT passed all 55 controls and all seven viewing stages. The guest received `WM_CLOSE` and exited with code 0, 6,454 ms after the driver requested closure. After reopening, it closed again with code 0 after 1,671 ms. The driver exited with code 0. The remaining hands-on launcher trial covers opening, editing or viewing, and repeating those runs from Recent runs. [Hands-on guide](tests/launcher_usability.en.txt)

In the same kit on Surface RT, Notepad2 4.2.25 displayed the document title and status line. Its editing area stayed blank and the menus and user input were unavailable. The revised trial checks the onscreen editor size, menu commands, visible text and mouse caret placement before checking saved bytes. A usability kit built with `--notepad2-driver` provides `check-notepad2.cmd` for this test and writes `notepad2-check.txt`. [Notepad2 driver](tests/notepad2_driver.c) · [Usability kit builder](tests/package_launcher_usability.py)

On Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), `check-notepad2.cmd` passed all eight Notepad2 4.2.25 stages on runtime `922d4cd`. The driver checked the visible menu, editor layout, rendered text and caret movement using mouse and keyboard messages. Edit, undo, redo, save, close and reopen completed with driver exit code 0. All 27 saved bytes matched the UTF-8 BOM and CRLF reference. [Notepad2 driver](tests/notepad2_driver.c) · [Windows comparison](https://github.com/che5ya/Rift86/actions/runs/48789019071/job/149996807983)

The `4210fe1` hands-on launcher trial on Surface RT reached `USER32!GetIconInfo` in Notepad2 and `OLE32!CoCreateInstance` in SumatraPDF. Both runs exited with code 1. The SumatraPDF arguments differed from the ones in the guide. The updated runtime translates the cursor's bitmap handles and returns `REGDB_E_CLASSNOTREG` for COM activation in the guest, where no class is registered. The kit includes `SumatraPDF-arguments.txt` with the tested command line. [Hands-on guide](tests/launcher_usability.en.txt)

On the same Surface RT with runtime `7157f78`, the Notepad2 4.2.25 hands-on trial completed two launcher runs with exit code 0 and the saved document matched the expected hash. The SumatraPDF 3.1.2 hands-on run reached `KERNEL32!GetEnvironmentVariableW` at `0x0047597c` and exited with code 1. Its arguments were recorded as different from the guide. The new runtime reports a missing variable in the empty guest environment, and the usability kit ships with the settings used by the automated viewing trial. [Hands-on guide](tests/launcher_usability.en.txt) · [Environment lookup control](tests/test_process_lookup_cli.py)

On Surface RT with runtime `45d87a2`, the hands-on SumatraPDF 3.1.2 trial opened and rendered the first page and recorded exit code 0. The toolbar area stayed blank and the document canvas retained its initial width after maximizing the frame. The updated runtime forwards window resize, keyboard and mouse input and maps owned toolbar commands. The updated driver verifies maximization and keyboard input, and `check-sumatra-ui.cmd` records toolbar visibility, size and button count on the device. [Hands-on guide](tests/launcher_usability.en.txt) · [PDF driver](tests/sumatra_driver.c)

On Surface RT with Windows RT 8.1 (ARM32, build 6.3.9600), runtime `84251c2` passed the hands-on SumatraPDF 3.1.2 trial with 160 million instructions per guest thread. The device check independently passed all ten stages, including maximum-window layout, a visible toolbar with 14 buttons and its image list, Page Down, keyboard zoom, 200% zoom, and reopening. The first window took 9,453 ms to close and the reopened window took 1,875 ms. A launcher run at the former 20-million default reached the instruction limit. [Hands-on guide](tests/launcher_usability.en.txt)

The first Surface RT timing pass at `76a87a1` completed all ten stages with the default GUI limit on both launches. SumatraPDF 3.1.2 had SHA-256 `91808c30b4759fe95b5333ef19ed1657268eb4579850492133fa71c04a1deeb4`. The first and second process runs recorded 21,031/1,359 ms and 10,375/437 ms of user/kernel CPU time. These are process totals for a single pass on Windows RT 8.1 (ARM32, build 6.3.9600). [PDF test driver](tests/sumatra_driver.c)

| Surface RT action | Elapsed time |
| --- | ---: |
| Open to the first rendered page | 5,203 ms |
| Maximize and check the canvas | 563 ms |
| Render page 2 after Page Down | 359 ms |
| Render page 2 at 200% zoom | 578 ms |
| Render page 3 at 200% zoom | 9,313 ms |
| Reopen to the first rendered page | 9,719 ms |

In a usability kit that includes `sumatra-driver.exe`, run `check-sumatra-ui.cmd` to verify ordinary desktop controls. The trial opens File, advances and zooms via the toolbar and opens and cancels the file picker. The runtime supports selecting one file inside the working folder used for this run. Use `check-sumatra-ui.cmd --performance` to record three restricted-mode passes with fresh settings and the previous timing inputs. `sumatra-ui-check.txt` records navigation and zoom command time, paint detection time and CPU time. Performance samples may share the operating system's file cache. [Hands-on guide](tests/launcher_usability.en.txt) · [Trial script](tests/launcher_usability_sumatra.cmd)

## Starting code and engine replacement

Rift86 starts from **mamaich’s Win86emu** and **satouhinata1’s unmerged PR #2**. Win86emu provides the starting code for PE loading, Win32 calls and callbacks. The PR adds instruction handlers, host tests and build changes. When incorporating a file from either revision, we record its origin, terms and dependencies. [Win86emu at 71c723f](https://github.com/MakiseKurisu/Win86emu/tree/71c723fcab44d5aae3b6b3c86c87154ad3c4abb5) · [PR #2](https://github.com/MakiseKurisu/Win86emu/pull/2) · [Provenance inventory](PROVENANCE.md)

The upstream dispatcher loads DOSBox and Bochs engine DLLs. Rift86 will replace that execution path and exclude both engines’ code, tables, binaries and settings from its builds and releases. The replacement implements the x86 instructions applications need using published CPU specifications and native x86 results.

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

**Earlier Surface RT result.** On Windows RT 8.1 (6.3.9600), the ARM32 runner built from `d6399e0` with clang 23.1.3 printed `1` on the first run (successful `CloseHandle`) and `0` on the second. The runner exited with status `0` both times. `fc /b` matched all 15 bytes after each run, and `result.txt` ended in `PASS`.

| File from the device test | SHA-256 |
| --- | --- |
| `write-file.exe` (guest) | `772028ec3b2d0df061f0624e6ee6b41b8c666ce1f5c7e04ad2de48832c76746b` |
| `rift86-output.bin` (output) | `22c13b2bdb22ad71a89b9acc94f85d8ccf5fa3a230828abc51fdd0e807b5bd90` |

**Native Windows result.** Windows Server 2022 x64 (10.0.20348.5870) ran the same x86 fixture under WOW64. The process exited with `1` both times, produced no standard output, and `fc /b` matched all 15 bytes after both runs. On the second run, `CREATE_NEW` still failed and preserved the original file. The fixture's final return value comes from `CloseHandle`, which returned `1` for the resulting handle value `0xffffffff` in this run. [Windows CI observations](https://github.com/che5ya/Rift86/actions/runs/47536435717)

**Surface RT retest passed.** The `eb3ea67` ARM32 runner built with clang 23.1.3 printed `1` on both runs of `write-file.exe` on Windows RT 8.1 (6.3.9600). Four probes matched the native Windows reference: duplicate `CreateFileW` returned `0xffffffff`, the subsequent `WriteFile` returned `0`, `CloseHandle(0xffffffff)` returned `1`, and `CloseHandle(NULL)` returned `0`. All six runner invocations exited with status `0`. After each invocation, `fc /b` matched the 15 output bytes. The device's `result.txt` ended in `PASS`. [Passing Windows reference](https://github.com/che5ya/Rift86/actions/runs/47536647631)

**Repeat the native comparison.** From the repository root, run `make windows-file-reference` with GNU Make and Python 3. Extract `build/Rift86-Windows-file-reference.zip` on a Windows 10 PC with an Intel x86 or x64 processor, such as a Surface Pro 1, and run `run-reference.cmd`. The script runs `write-file.exe` directly under Windows twice and records both process exit codes, standard output and byte comparisons. Upload `native-result.txt` from the top level of the extracted package to report the result.

## Testing nested window callbacks

The `window-callback.exe` guest registers a window class, creates one hidden `WS_POPUP` window and sends it `WM_APP + 1` using `SendMessageW`. Its window procedure sends `WM_APP + 2` to the same window before the first message returns. Both callbacks receive four 32-bit arguments and return with `RET 16`, which removes the arguments from the guest stack. After the outer call returns, the guest destroys the window and unregisters the class.

On Windows the runner uses USER32's `RegisterClassW`, `CreateWindowExW`, `SendMessageW`, `DestroyWindow` and `UnregisterClassW`. The bridge forwards same-thread application messages (`0x8000`–`0xbfff`) for the window it owns, passing WPARAM and LPARAM as 32-bit values. Windows handles system messages through the native default procedure. Linux uses a synchronous model to exercise guest callback order, arguments and stack restoration.

At `51ba9f0`, Windows Server 2022 x64 (10.0.20348.5870) ran the same guest twice (SHA-256 `7cd116474d3dd7df5a16e19f35af1fd3b8b56c66a9c3de815caec755e23ad704`). The native i386 process exited with code `42` and empty standard output. The x64 Rift86 runner built with the Windows SDK dispatched both messages through USER32, printed `42` and exited with code `0`. Separately, the Linux adapter test verified that two concurrent threads kept their own guest state during nested callbacks. [Windows CI results](https://github.com/che5ya/Rift86/actions/runs/47538878354)

On Surface RT running Windows RT 8.1 (6.3.9600), the ARM32 runner built from `3e7dba2` with clang 23.1.3 printed exactly `42\r\n` and exited with code `0`. The device's `fc /b` comparison matched all four output bytes, and `result.txt` ended in `PASS`. All eight files from the distributed ZIP, including the x86 guest and ARM32 binaries, were byte-for-byte identical in the returned archive.

To repeat the test, use `make device-window-test` with the ARM toolchain below to build `build/Rift86-SurfaceRT-window-test.zip`. On Surface RT, extract the package, run `run-test.cmd` and return the top-level `result.txt`. The expected runner output is `42` with exit code `0`. For native x86 Windows comparison, extract the `build/Rift86-Windows-window-reference.zip` built by `make windows-window-reference`, run `run-reference.cmd` and collect its `result.txt`. The native guest should exit with code `42` and empty standard output.

## 7-Zip 25.01 archive workflow

**Verified on Surface RT.** On Windows RT 8.1 (ARM, build 6.3.9600), the `5d26d56` runner built with clang 23.1.3 passed all seven controls, which printed `42` through `48` and exited with code `0`. The official i386 7-Zip 25.01 completed `i`, `a`, `l`, `t` and `x` with exit code `0`, creating a 457-byte `corpus.7z`. It also listed, tested and extracted the independent reference archive. For both archives, the restored paths, bytes and SHA-256 hashes of `한글.txt` and `nested/payload.bin` matched the inputs. The device report ended in `Rift86 archive workflow: PASS`. The returned `result.txt` has SHA-256 `6330d3c2989020a38cb06e589dd1467c70e4a86692e9b8069f68891d1710894d`.

**Verified on Linux x86-64.** Rift86 loaded all 144 imports of the official i386 `7za.exe` and executed its entry at `0x004a6ae4`. Information, archive creation, listing, integrity testing and extraction all exited with code `0`. The restored paths and both file hashes matched the inputs. Rift86 also listed, tested and extracted the independent reference archive. A native Linux build of 7-Zip 25.01 extracted the guest-created archive and reproduced the same two files.

On Windows Server 2022 x64 (10.0.20348.5870), the x64 Rift86 runner also completed the five commands and verified both archive readbacks.

Use the unmodified i386 `7za.exe` from the root of the official 7-Zip 25.01 Extra archive. Process mode passes the guest a command line and returns its exit code. For example, `build/rift86-run --trace --process /path/to/7za.exe i` runs its information command. The trace records PE loading, guest entry and calls to imported functions on standard error. [Release and input hashes](tests/sevenzip_release.json)

```sh
make test-sevenzip-workflow SEVENZIP_DIR=/path/to/extra
```

The Linux test runs 7-Zip's information (`i`) and create (`a`) commands, then lists (`l`), tests (`t`) and extracts (`x`) the resulting archive. It checks the names and SHA-256 hashes of `한글.txt` and `nested/payload.bin`. A separate test always attempts to list, test and extract a 457-byte archive made with the official 25.01 Linux tool. Look in `build/sevenzip-workflow/trial-*/result.txt` for each command, exit code and outcome. The same directory contains the captured output and diagnostics. [Workflow test](tests/test_sevenzip_workflow.py) · [Reference archive generator](tests/fixtures/make_sevenzip_reference.py)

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

**Earlier automated checks on Surface RT.** On a first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), the Rift86 runner built from `2b66663` with clang 23.1.3 passed all ten checks with Notepad2 4.2.25 (i386). The three controls verified nested window callbacks, C++ strings and CRT sorting. The driver edited through direct Scintilla messages, then saved and reopened the document. The driver exited with code 0. The saved file matched all 27 reference bytes, including the UTF-8 BOM and CRLF line endings.

On the **Linux host**, Rift86 loads all 504 imports of the pinned i386 Notepad2 4.2.25, registers its four guest window classes, and runs Scintilla's window creation callback. The runner now returns an error HRESULT for optional OLE drop registration and continues through font measurement, client geometry and scroll state, and conversion of the toolbar bitmap to an image list. At `6c47e95`, Surface RT (Windows RT 8.1 ARM32, build 6.3.9600) passed the window control and reached the same `COMCTL32!CreateStatusWindowW` call as the Windows x64 Rift86 runner. The updated Linux runner creates the common controls and reaches the MSVCP60 `std::_Lockit` constructor before the document opens. [Guest executable and notices](PROVENANCE.md#notepad2-4225-test-guest)

At `67074d1`, the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600) passed the nested window control and reached `OLE32!RegisterDragDrop` during Notepad2 startup. The Windows x64 Rift86 runner reached the same call. The native x86 reference under WOW64 on Windows Server 2022 passed open, edit, save and reopen. It exited with status 0 and the saved document SHA-256 was `1a03408e4c9086c5cfeb69d1ed3e0587f9aa4d1e2c7e47d270e0e75333ebdd11`. [Windows reference run](https://github.com/che5ya/Rift86/actions/runs/47636216184/job/146039883255)

At `b292691`, both the window control and Notepad2 4.2.25 runs on Surface RT (Windows RT 8.1 ARM32, build 6.3.9600) stopped before guest entry with `0xC0000139` (DLL entry point not found). The ARM32 executable newly imported four COMCTL32 subclass functions by name. The updated runner resolves them when creating a system control, using names or legacy ordinals, and the device packager checks the ARM32 import table. The Surface RT run at `8df8904` passed the window control and reached the same `std::_Lockit` constructor as Windows x64.

The current runtime handles the observed VC6 locks and narrow strings, the CRT sort callback, Unicode file opening and the Windows message queue. The trial also runs independent C++ string and CRT sorting controls before starting the editor. On Windows x64 at `02f0225`, Rift86 opened the file, edited it, undid and redid the edit, and saved the expected bytes. The `2b66663` Windows x64 run also passed clean closure and reopening. The three independent controls passed and the final file SHA-256 matched the native x86 reference. [Passing Windows trial](https://github.com/che5ya/Rift86/actions/runs/47665640359/job/146132851067) [Windows trial](https://github.com/che5ya/Rift86/actions/runs/47665458186/job/146132268871)

The script first runs an i386 window control that checks nested callbacks and returns 42. It records this as `[window-control] PASS` and runs the editor even if the control fails. The driver opens `한글.txt` in a fresh directory, checks its text in Notepad2’s Scintilla editor, replaces `둘째 줄` with `수정한 줄`, and invokes Save. It checks the UTF-8 BOM, both CRLF line endings and every saved byte, closes the application and verifies the text in a fresh instance. The Windows reference workflow runs the same driver against native x86 Notepad2 and against the x64 Rift86 runner. [Test driver](tests/notepad2_driver.c) · [Windows reference](.github/workflows/windows-notepad2-reference.yml)

To build the device ZIP with the ARM32 toolchain, supply the pinned publisher archive or the pinned executable redistributed by TortoiseGit. Run the command for the file you have.

```sh
make device-notepad2-test NOTEPAD2_ARCHIVE=/path/to/notepad2_4.2.25_x86.zip
make device-notepad2-test NOTEPAD2_EXE=/path/to/Notepad2.exe
```

Extract `build/Rift86-SurfaceRT-Notepad2.zip` on Surface RT and run `run-test.cmd` from that folder. Keep the editor visible for the screen check. The script writes `result.txt` beside it. A full pass requires eleven `PASS` markers (window-control, cpp-string, crt-sort, open, interface, edit, undo, redo, save, close and reopen), `Notepad2 workflow: PASS`, a driver exit code of 0 and a byte-for-byte match for the saved file. If a stage stops, the report records the last completed stage and the driver or guest diagnostic. [Pinned download URLs and SHA-256 checksums](tests/notepad2_release.json)

## SumatraPDF 3.1.2 viewing trial

Build the Surface RT ZIP with `make device-sumatra-test` using the ARM32 toolchain below. Extract `build/Rift86-SurfaceRT-SumatraPDF.zip` into a fresh directory and run `run-test.cmd` with a visible desktop. The script runs the controls before starting the original portable i386 SumatraPDF from the publisher. It downloads and verifies the pinned ZIP if `SumatraPDF-3.1.2.zip` is absent beside the script. Each run uses a fresh working directory and enables tabs in the viewer settings. Process mode defaults to 160 million instructions per guest thread for Windows GUI executables and 20 million for console executables. `--max-steps N` overrides the default. The driver uses the default and records wall-clock response times and process CPU time. Canvas checks poll every 250 ms, so the response timings include the detection delay.

The trial opens a generated PDF, checks that the last page is the third by its rendered marker, navigates to pages 2 and 3, checks that 200% zoom increases the rendered area of a colored marker, closes the viewer, and verifies page 1 again in a fresh process. See `result.txt` for each stage, the captured Rift86 trace and any skipped checks. [Test driver](tests/sumatra_driver.c) · [Windows reference workflow](.github/workflows/windows-sumatra-reference.yml)

On Windows at `c9819f0`, native x86 SumatraPDF passed all seven viewer stages. The x64 Rift86 runner passed the two controls and accepted the file-backed PE certificate table. It stopped before guest entry at PE data directory #6 (debug metadata). The same executable also declares a PE TLS directory. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/47669474175/job/146144978539)

On the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), the `c9819f0` kit passed both controls and matched the SHA-256 of the downloaded publisher ZIP. Guest setup stopped when PowerShell tried to load `System.IO.Compression.FileSystem`. The updated kit uses the core .NET `DeflateStream` to extract the verified release. For an offline run, put the unchanged publisher `SumatraPDF-3.1.2.zip` or its `SumatraPDF.exe` beside `run-test.cmd`. The script checks the pinned digest before using either input.

At `120aec3`, the Windows native x86 test extracted the verified ZIP with `DeflateStream` and passed all seven viewer stages. The Windows x64 Rift86 trial verified the offline executable and accepted the PE debug directory. It stopped before guest entry at directory #9 (thread-local storage). [Windows trial](https://github.com/che5ya/Rift86/actions/runs/47712409698/job/146280914010)

On Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), the `120aec3` retest passed both controls, extracted the original i386 SumatraPDF 3.1.2 ZIP and matched the pinned SHA-256 digests of the ZIP and executable. Rift86 stopped before guest entry at the same PE directory #9. The report recorded `[open] BLOCKED` and driver exit code 2.

The SumatraPDF kit also runs `tls-control.exe` before the viewer. It checks that the initial guest thread receives the TLS template and that two ordered process-attach callbacks update the same thread's storage before entry. The same PE32 fixture runs in native x86 Windows and in Rift86 process mode. [TLS control fixture](tests/test_pe_tls.py)

At `59302e0`, the TLS control exited with 42 on both native x86 Windows and the x64 Rift86 runner. The native viewer passed all seven stages. Rift86 accepted SumatraPDF's PE TLS directory and stopped in load configuration before guest entry. The guest declares a 92-byte embedded load configuration and sets `GuardFlags = 0x100` for Control Flow Guard (CFG) instrumentation. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/47829050150/job/146662787237)

On Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), the `59302e0` kit passed all three controls. The TLS control ran both process-attach callbacks and returned 42. The downloaded SumatraPDF 3.1.2 i386 ZIP and extracted executable matched the pinned SHA-256 digests. The viewer stopped in PE load configuration before guest entry, matching the Windows x64 Rift86 trial. The device report marked `[open] BLOCKED`.

The SumatraPDF package includes a table-free PE32 CFG control. It checks an in-image target through the Win32 x86 check-pointer ABI and confirms that the guard call keeps the target in ECX and preserves stack balance. In Rift86 mode, a second control expects rejection of a null target before transfer. [CFG controls](tests/test_pe_cfg.py)

At `c8e3727`, native x86 Windows passed the CFG control and all seven viewer checks. Windows x64 Rift86 accepted the valid CFG control and rejected the null target. Rift86 bound all 602 SumatraPDF imports, initialized its guard slot and static TLS, and entered the application at `0x0064a269`. After executing the prefixed near RET that had previously stopped startup, it reported an unsupported instruction beginning with the `LOCK` prefix `F0` at guest address `0x0064bc6a`. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/47836743205/job/146689579548)

Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600) passed all five controls in the `c8e3727` kit, including the valid CFG call and rejection of the null target. The original SumatraPDF 3.1.2 i386 ZIP and executable matched their pinned SHA-256 digests. The device runner bound all 602 imports, initialized the guard slot and static TLS, entered the viewer at `0x0064a269` and called `KERNEL32!IsProcessorFeaturePresent`. It then stopped at the same `LOCK` prefix (`F0`) at `0x0064bc6a` seen on Windows x64 and recorded `[open] BLOCKED`.

At `b08f598`, the `LOCK CMPXCHG`, `LoadLibraryExW` and dynamic TLS controls passed in native x86 Windows and Windows x64 Rift86. The Rift86 viewer passed critical-section initialization and the BND-prefixed branches, then stopped at `KERNEL32!GetProcessHeap` at `0x00666d85` before opening the PDF. The native viewer passed all seven viewing stages. With `--trace`, unsupported instructions report up to 15 bytes from the executable section. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/47851821822/job/146742204761)

On the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), the `6432fa5` kit passed all eight controls. The publisher's SumatraPDF 3.1.2 i386 ZIP and extracted executable matched their pinned SHA-256 digests. Rift86 bound all 602 imports and reached `KERNEL32!GetProcessHeap` at `0x00666d85`, the same call as on Windows x64. The report recorded `[open] BLOCKED` before any page rendered and driver exit code 2.

At `d7964eb`, the Windows x64 Rift86 runner passed all ten controls. The heap and file-type controls also passed in native x86 Windows. Rift86 ran past `GetProcessHeap`, `LOCK INC`, `GetFileType` and `GetCommandLineA`. The viewer stopped at `KERNEL32!GetStringTypeW` at `0x00667f3d`, before PDF rendering. The native viewer completed all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/47865792604/job/146791633365)

On the first-generation Surface RT with Windows RT 8.1 (ARM32, build 6.3.9600), all ten controls in the `e185e3d` kit passed. The publisher's ZIP and extracted SumatraPDF 3.1.2 i386 executable matched their pinned SHA-256 digests. The viewer bound 602 imports and ran through heap and command-line initialization. It passed `GetACP`, `GetCPInfo` and `MultiByteToWideChar` before stopping at the same `GetStringTypeW` call at `0x00667f3d`. The device recorded `[open] BLOCKED` and driver exit code 2.

At `1fb93ae`, the Windows x64 Rift86 runner passed all twelve controls. Native x86 Windows also passed the character classification, locale mapping and extended locked-instruction controls, and the native viewer completed all seven viewing stages. Rift86 ran through `GetStringTypeW`, `LCMapStringW` and `LOCK XADD`. It stopped before the first page at x87 `FNCLEX` (`DB E2`) at `0x0064a073`. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/47950328161/job/147086438850)

On the first-generation Surface RT with Windows RT 8.1 (ARM32, build 6.3.9600), the `1355a85` kit passed all twelve controls. The publisher ZIP and extracted i386 SumatraPDF 3.1.2 executable matched their pinned hashes. Rift86 bound all 602 imports and stopped at the same x87 `FNCLEX` at `0x0064a073`. The report recorded `[open] BLOCKED` and driver exit code 2.

At `6037c40`, Windows x64 Rift86 passed all fifteen controls. The x87, ANSI module-path and SLIST controls also passed in native x86 Windows. Rift86 ran through `FNCLEX`, `GetModuleFileNameA` and `InitializeSListHead`. The viewer stopped before the first page at `KERNEL32!CreateEventW` at `0x0064a310`. The native viewer passed all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/47953422309/job/147097153793)

On the first-generation Surface RT with Windows RT 8.1 (ARM32, build 6.3.9600), the `cb26738` kit passed all fifteen controls and verified both publisher hashes. Rift86 bound all 602 imports and called `InitializeSListHead`, `GetEnvironmentStringsW` and `FreeEnvironmentStringsW` before stopping at the same `KERNEL32!CreateEventW` call. The first page was blocked and the driver exited with code 2.

At `f334e6a`, Windows x64 Rift86 passed all eighteen controls. Native x86 Windows passed both event controls, the x87 stack control and all seven viewing stages. The Rift86 viewer passed `CreateEventW`, `FLDZ` and x87 real stores before stopping at `KERNEL32!CreateThread` at `0x004b6055`. The first page remained blocked. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48066869176/job/147479057974)

On the first-generation Surface RT with Windows RT 8.1 (ARM32, build 6.3.9600), the `0a72f7e` kit passed all eighteen controls, including named events, multiple-object waits and x87 stack operations. Both publisher hashes matched. SumatraPDF bound 602 imports and stopped at the same `KERNEL32!CreateThread` call before rendering the first page. The report recorded `[open] BLOCKED` and driver exit code 2.

At `2a333a2`, both Windows routes passed the guest thread and static TLS controls. The Rift86 viewer ran past `CreateThread`, `SetEvent` and `ResetEvent`, then stopped at `KERNEL32!GetUserDefaultLCID` at `0x00669445`. The native viewer completed all seven stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48092319629/job/147568971325)

The `4874e33` Windows trial passed all twenty-three Rift86 controls. SumatraPDF passed user locale lookup and obtained the guest system directory. Its system DLL initialization then attempted a null write at `0x0042ec74` after `LoadLibraryW` rejected the full path. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48093873756/job/147574578344)

At `0055291`, Windows x64 Rift86 passed all twenty-three controls, including loading `kernel32.dll` and `ntdll.dll` through the virtual system directory. SumatraPDF started a worker at `0x004b7430` and completed system DLL initialization before stopping at `KERNEL32!GetTempPathW` at `0x0042d832`. The first page remained blocked. The native x86 viewer passed all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48094410464/job/147576499130)

On the first-generation Surface RT with Windows RT 8.1 (ARM32, build 6.3.9600), `d658c40` passed all twenty-three controls. Both publisher hashes matched. SumatraPDF bound 602 imports, started its worker, initialized the system DLLs and stopped at `KERNEL32!GetTempPathW` at `0x0042d832`. The report recorded `[open] BLOCKED` and driver exit code 2.

The temporary file and registry controls passed on native x86 Windows and Windows x64 Rift86. The viewer advanced through `GetTempPathW` and `RegOpenKeyExW`, then through `GetFullPathNameW` and `GetLongPathNameW`. At `5496271` it stopped at `KERNEL32!CreateToolhelp32Snapshot` at `0x004cb63d`. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48101496694/job/147601731409)

At `8b7d9e3`, all twenty-seven Rift86 controls passed on Windows x64, including the module snapshot and extended memory status. SumatraPDF read its module list and memory information before reaching x87 `FILD` at `0x004cb565`. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48102202748/job/147604262080)

At `8515468`, Windows x64 Rift86 passed all twenty-eight controls. The native x86 reference also passed the new controls and all seven viewing stages. Rift86 executed `FILD` and stopped at x87 `FCHS` (`D9 E0`) at `0x004cb575`, before rendering the first page. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48102842058/job/147606502543)

On the first-generation Surface RT with Windows RT 8.1 (ARM32, build 6.3.9600), `10828fd` passed all twenty-eight controls. SumatraPDF read its module and memory information, passed `FILD` and stopped at the same `FCHS`. The first page did not render and the driver returned code 2.

At `b15529f`, Windows x64 Rift86 passed all twenty-nine controls, and the native x86 reference passed the new x87 arithmetic control and all seven viewing stages. Rift86 passed `FCHS` and continued to x87 `FXCH ST(1)` (`D9 C9`) at `0x004cb58d`. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48108167645/job/147625522102)

At `45ae177`, Windows x64 Rift86 passed all thirty controls, including x87 exchange, comparisons and integer stores. SumatraPDF passed `FXCH` and stopped before the first page at `FLDLG2` (`D9 EC`) at `0x0066d45f`. The instruction bytes show `FYL2X` later in the same sequence. The native x86 reference passed the new control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48109885386/job/147631683340)

On the first-generation Surface RT with Windows RT 8.1 (ARM32, build 6.3.9600), `6e4342c` passed all thirty controls. The verified SumatraPDF 3.1.2 i386 executable stopped at the same `FLDLG2`. The report recorded `[open] BLOCKED` and driver exit code 2.

At `0fb75eb`, Windows x64 Rift86 passed all thirty-one controls, and the native x86 reference passed the logarithm control and all seven viewing stages. Rift86 passed `FLDLG2` and `FYL2X`. The viewer stopped before its first page at x87 `FRNDINT` (`D9 FC`) at `0x0066e471`. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48113679894/job/147645210029)

At `6a4333e`, Windows x64 Rift86 passed all thirty-two controls. The viewer passed `FRNDINT`, initialized OLE and common controls, and stopped at `gdiplus.dll!GdiplusStartup` at `0x0041e818`. The first page did not render. The native x86 reference passed the rounding control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48114301483/job/147647427888)

On the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), `d35d183` passed all thirty-two controls. The verified SumatraPDF 3.1.2 i386 executable passed the x87 logarithm and rounding code and stopped at the same `GdiplusStartup`. The report recorded `[open] BLOCKED` and driver exit code 2.

At `5dd2ede`, Windows x64 Rift86 passed all thirty-four controls, including GDI+ startup, notifications and bitmap drawing. The native x86 reference passed both new controls and all seven viewing stages. Rift86 continued through GDI+ initialization and window-class registration to `KERNEL32!GetFileAttributesExW` at `0x004a950e`. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48192327796/job/147923092563)

At `c9615de`, Windows x64 Rift86 passed all thirty-five controls and SumatraPDF opened and read its settings file. The viewer reached `KERNEL32!SystemTimeToFileTime` at `0x004c9552` while processing those settings. The native x86 reference passed the file metadata control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48193043251/job/147925543150)

At `4be5b99`, Windows x64 Rift86 passed all thirty-six controls. SumatraPDF processed the UTC date and loaded its window icon and a stock GDI object. It stopped before rendering the first page at `GDI32!CreateBitmap` at `0x0041d906`. The native x86 reference passed the calendar control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48193494565/job/147927120688)

On the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), `a17bc72` passed all thirty-six controls, including GDI+ bitmap drawing and pixel readback. The verified SumatraPDF 3.1.2 i386 executable stopped before the first page at the same `CreateBitmap`. The report recorded `[open] BLOCKED` and driver exit code 2.

At `38fc4b7`, Windows x64 Rift86 passed all thirty-seven controls. The viewer created the splitter bitmap and pattern brush and then stopped at `USER32!LoadCursorW` at `0x0041d9ce` while loading its own cursor. The native x86 reference passed the pattern control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48331502743/job/148400967301)

At `a1d5a12`, Windows x64 Rift86 passed all thirty-eight controls. The viewer registered `SUMATRA_PDF_FRAME`, loaded its cursor and bitmap resources, and reached `USER32!ShowScrollBar` at `0x004148b8` before rendering the first page. The native x86 reference passed the window assets control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48332528122/job/148404610017)

At `fc80462`, Windows x64 Rift86 passed all thirty-nine controls. SumatraPDF continued past `ShowScrollBar` to `USER32!CreateMenu` at `0x004bdcc1`. The first page did not render. The native x86 reference passed the scrollbar control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48333238630/job/148407156869)

On the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), `7d3d294` passed all thirty-nine controls. The verified SumatraPDF 3.1.2 i386 executable reached the same `CreateMenu` call. The driver recorded `[open] BLOCKED`, skipped the six remaining viewer stages and exited with code 2.

At `71b4a36`, Windows x64 Rift86 passed all forty controls and SumatraPDF attached its main menu to the window. The viewer reached `gdiplus.dll!GdipCreatePath` at `0x004ac0da` before it drew the first page. The native x86 reference passed the menu control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48342954894/job/148442194676)

At `a8adc51`, Windows x64 Rift86 passed all forty-one controls, and SumatraPDF built its tab outline and retrieved its path data. The viewer stopped before the first page at `USER32!SystemParametersInfoW` at `0x004add91` while reading the default UI font. The native x86 reference passed the GDI+ path control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48344507960/job/148447756178)

At `a5c5aa9`, Windows x64 Rift86 passed all forty-two controls. SumatraPDF created the default UI font and populated the toolbar image list. It stopped at a `SendMessageW` call at `0x004abc95` during toolbar setup. The native x86 reference passed the window metrics control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48345403418/job/148450980661)

On the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), `290bdc0` passed all forty-two controls. The verified SumatraPDF 3.1.2 i386 executable stopped at the same guest instruction. The control trace identified `TB_ADDBUTTONSW` (`0x0444`) on the native toolbar. The driver recorded `[open] BLOCKED`, skipped the six remaining stages and exited with code 2.

At `9e2efed`, Windows x64 Rift86 passed all forty-three controls. SumatraPDF added the toolbar buttons, inserted the toolbar into its rebar and assigned fonts to the page navigation controls. It stopped before the first page at `USER32!SetWindowLongW` at `0x004ab92b` while replacing the edit control's window procedure. The native x86 reference passed the toolbar control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48349393744/job/148465400030)

At `a74f52f`, Windows x64 Rift86 passed all forty-three controls, including the toolbar and edit control workflow. SumatraPDF installed its page-number callback and reached `USER32!GetWindowDC` at `0x00427c64` while measuring the page label. The native x86 reference passed all seven viewer stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48349897987/job/148467224798)

At `1740522`, Windows x64 Rift86 passed all forty-three controls. SumatraPDF measured the page label and positioned the controls. Before rendering page one, it reached `USER32!SetClassLongW` at `0x004aa7a4` while setting the find box cursor. The native x86 reference passed all seven stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48350394589/job/148468995037)

On the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), `60d985e` passed all forty-three controls. The verified SumatraPDF 3.1.2 i386 executable reached the same `SetClassLongW` call. The driver recorded `[open] BLOCKED`, skipped the six remaining stages and exited with code 2.

At `410606b`, Windows x64 Rift86 passed all forty-four controls. SumatraPDF set the search-box cursor and called `HideCaret`. It then reached `USER32!DefWindowProcW` at `0x0042ce14`. The native x86 reference passed the cursor control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48352956982/job/148478270586)

At `bc223f2`, Windows x64 Rift86 passed all forty-four controls. The viewer continued past default window processing and reached `BTS [ESP], EAX` at `0x0065a30d`. The driver recorded `[open] BLOCKED`. The native x86 reference passed the caption and cursor control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48353874815/job/148481585647)

At `b101eb2`, Windows x64 Rift86 passed all forty-five controls. SumatraPDF executed the register-indexed bit operations and reached x87 `FSQRT` at `0x0067265c` before rendering the first page. The native x86 reference passed the bit instruction control and all seven viewer stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48354829341/job/148485021236)

At `5b40d3b`, Windows x64 Rift86 passed all forty-six controls. SumatraPDF executed `FSQRT` and reached `USER32!BeginDeferWindowPos` at `0x00418d76` during batched window layout. The first page had yet to render. The native x86 reference passed the square-root control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48355812610/job/148488601526)

On the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), the `c83459e` kit passed all forty-six controls. The verified SumatraPDF 3.1.2 i386 executable reached the same `BeginDeferWindowPos` call. The driver recorded `[open] BLOCKED`, skipped six stages and exited with code 2.

At `f0c6c7e`, Windows x64 Rift86 passed all forty-seven controls. SumatraPDF completed the deferred layout calls and stopped at `SendMessageW` at `0x004a5669` while setting the find box's modification flag (`EM_SETMODIFY`). The native x86 reference passed the layout control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48546578386/job/149152216002)

At `1279d99`, Windows x64 Rift86 passed all forty-eight controls. SumatraPDF continued past `EM_SETMODIFY` to `USER32!SetWindowLongW` at `0x004aa741`. The first page had yet to render. The native x86 reference passed the edit state control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48547351934/job/149154903421)

At `fdab9bb`, Windows x64 Rift86 passed all forty-nine controls. SumatraPDF updated the window styles, restored the caret, and reached `USER32!PostMessageW` at `0x004b3361`. The driver recorded `[open] BLOCKED` before the first page. The native x86 reference passed the window style control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48547999616/job/149157180000)

On the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), the `7ac3fc2` kit passed all forty-nine controls. The verified SumatraPDF 3.1.2 i386 executable reached the same `PostMessageW` call. The driver recorded `[open] BLOCKED`, skipped six stages and exited with code 2.

At `4e3a2d0`, Windows x64 Rift86 passed all fifty controls, including posting from a worker to a message-only window. SumatraPDF reached `DefWindowProcW` through an indirect jump at `0x0042f94f` in that window's creation callback. Rift86 reported a stack imbalance and stopped before rendering the first page. The native x86 reference passed the posted-task control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48550201596/job/149164844608)

At `c11a7a0`, Windows x64 Rift86 passed all fifty controls with the stdcall tail jump in the message-only window control. SumatraPDF created its task window, continued through `PostMessageW` and stopped before rendering at `KERNEL32!RaiseException` at `0x0043121b`. The native x86 reference passed all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48550781036/job/149166890382)

At `28da536`, Windows x64 Rift86 passed all fifty controls. SumatraPDF continued through the thread-name notification to `SHLWAPI!PathIsNetworkPathW` at `0x00430122`. The driver recorded `[open] BLOCKED` before the first page. The native x86 reference passed all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48551401952/job/149169101237)

On the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), the `8c3d2d8` kit passed all fifty controls. The verified SumatraPDF 3.1.2 i386 executable stopped at the same `PathIsNetworkPathW` call. The driver recorded `[open] BLOCKED`, skipped six stages and exited with code 2.

At `30d41f4`, Windows x64 Rift86 passed fifty-one controls. SumatraPDF classified the document path, entered its message loop and reached `USER32!KillTimer` at `0x004b346f` while handling a repaint request. The first page had yet to render. The native x86 reference passed the path control and all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48556795134/job/149188112110)

At `95beb1e`, Windows x64 Rift86 passed fifty-two controls, including window timer replacement and delivery. SumatraPDF continued past `KillTimer` and stayed running. The driver timed out at the first-page pixel check and recorded `[open] BLOCKED`. The native x86 reference passed all seven viewing stages. [Windows trial](https://github.com/che5ya/Rift86/actions/runs/48557816740/job/149191714761)

At `523efe3`, Windows x64 Rift86 passed all fifty-two controls. SumatraPDF received `WM_PAINT`, obtained a paint DC and called `FillRect`. It stopped at `GDI32!CreatePen` at `0x004b18cb` before the first page. The Windows paint DC and bitmap transfer tests also passed. [Windows viewer trial](https://github.com/che5ya/Rift86/actions/runs/48559235991/job/149196763743) · [Windows GDI tests](https://github.com/che5ya/Rift86/actions/runs/48559308182/job/149197023160)

At `78b0be1`, Windows x64 Rift86 passed all fifty-two controls. SumatraPDF drew the page frame, copied the canvas buffer through `BitBlt` and called `EndPaint`. A worker then stopped at `KERNEL32!CreateFileMappingW` at `0x004811c1`. The first-page color marker was absent and the driver reported `[open] BLOCKED`. The native x86 reference passed all seven viewing stages. [Windows viewer trial](https://github.com/che5ya/Rift86/actions/runs/48559807956/job/149198769179)

On the first-generation Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), the `e3fc692` kit passed all fifty-two controls. The verified SumatraPDF 3.1.2 i386 executable reached `USER32!DrawTextW` at `0x00427b65`. The driver recorded `[open] BLOCKED`, skipped six stages and exited with code 2.

At `14028fb`, Windows x64 Rift86 passed all fifty-four controls. SumatraPDF rendered the first page with 1,850 red marker pixels, matching the native x86 reference. The next page request was interrupted when the render thread reached its instruction limit. [Windows viewer trial](https://github.com/che5ya/Rift86/actions/runs/48565260997/job/149218168500)

At `dc86848`, Windows x64 Rift86 passed all fifty-four controls and all seven viewing stages with a 160 million instruction limit per guest thread. SumatraPDF rendered page 1, confirmed three pages, navigated to pages 2 and 3, zoomed to 200%, closed and reopened to page 1. The driver exited with code 0. [Passing Windows viewer trial](https://github.com/che5ya/Rift86/actions/runs/48565645872/job/149219530458)

On Surface RT running Windows RT 8.1 (ARM32, build 6.3.9600), the `284057b` package passed the same fifty-four controls and all seven SumatraPDF 3.1.2 viewing stages. The run verified the colored markers at each page and at 200% zoom. Closing and reopening the document passed and the driver exited with code 0.

## 7-Zip 25.01 startup test history

The test guest is the root-level i386 `7za.exe` in the official `7z2501-extra.7z` archive (858,112 bytes). On Linux at `eb100c4` (runtime unchanged since `3e7dba2`), `./build/rift86-run /path/to/7za.exe` exited with code `1` before the guest entry point. The diagnostic was `PE32 load: unsupported nonempty PE data directory`. The first directory unsupported by that runner was #2, resources, at RVA `0xd8000` with size `0x7d0`. That runner accepted only the executable path. [Pinned release files](tests/sevenzip_release.json)

On Surface RT running Windows RT 8.1 (ARM, build 6.3.9600), the `053eb00` runner built with clang 23.1.3 exited with code `1` and empty standard output. Its error matched the Linux diagnostic above. The device report recorded `BLOCKED` before guest entry. [Device report recorded at c861fae](https://github.com/che5ya/Rift86/commit/c861fae1891b9ee711d8a5272feb4963097684a8)

On Windows Server 2022 (build 20348), the native i386 7-Zip 25.01 executable returned `0` for both archive creation (`a`) and extraction (`x`). The restored paths `한글.txt` and `nested/payload.bin` and their SHA-256 hashes matched the inputs. [Native Windows reference](https://github.com/che5ya/Rift86/actions/runs/47542610556)

The loader accepts a resource directory (#2) as data when it fits within the initialized bytes of one section and its root header and entry table fit inside the directory. On Linux and on Windows Server 2022 x64 (10.0.20348.5870) at `5dc9423`, `resource-control.exe` read a four-byte value directly from its resource payload. The runner printed `42` and exited with code `0`. The unchanged `7za.exe` produced no standard output and exited with code `1` before entry. Its diagnostic was `PE32 load: unsupported nonempty PE data directory #5` (base relocations). The control exited with code `42` and empty output when run directly on Windows. Resource-tree traversal and Win32 resource APIs remain unimplemented. [Windows batch and native results](https://github.com/che5ya/Rift86/actions/runs/47543610087)

On the same Surface RT (Windows RT 8.1, build 6.3.9600), the `5dc9423` ARM32 runner built with clang 23.1.3 printed `42` for the resource control and exited with code `0`. For 7-Zip it exited with code `1`, with empty standard output and the same directory #5 diagnostic as on Linux and Windows x64. The device report recorded `PASS` for the control and `BLOCKED` for 7-Zip before guest entry.

The current loader validates directory #5 at the preferred guest base. It accepts ABSOLUTE padding and checks each four-byte HIGHLOW target. The base delta is zero, so the target bytes stay unchanged. At `cd0e082`, the Linux and Windows Server 2022 x64 (10.0.20348.5870) runners printed `42` for `resource-control.exe` and `43` for `relocation-control.exe`, each with exit code `0` and empty standard error. The unchanged 7-Zip exited with code `1` before guest entry, with empty standard output and the diagnostic `PE32 load: unresolved PE import: OLEAUT32.dll!#10`. The Windows test script exited with code `0`. Run directly on Windows, the two controls exited with codes `42` and `43` and no output. Native 7-Zip again returned `0` for both `a` and `x`, with matching restored paths and file hashes. [Windows CI results](https://github.com/che5ya/Rift86/actions/runs/47546475860)

On Surface RT (Windows RT 8.1, ARM, build 6.3.9600), the `cd0e082` runner built with clang 23.1.3 printed `42` for the resource control and `43` for the relocation control. Both runs exited with code `0` and empty standard error. The same 7-Zip passed directory #5 and stopped before guest entry with `PE32 load: unresolved PE import: OLEAUT32.dll!#10`, exit code `1` and no standard output.

The bridge now resolves `OLEAUT32.dll!#10` (`VariantCopy`) and the same function by name. It copies a 16-byte x86 VARIANT when the source and initialized destination each have type `VT_EMPTY` or `VT_I4`. At `c5bb2dd` the Linux and Windows Server 2022 x64 (10.0.20348.5870) runners printed `42`, `43` and `44` for the three controls. Each exited with code `0` and empty standard error. Run directly on the same Windows host, the i386 controls exited with codes `42`, `43` and `44` and no output. The unchanged 7-Zip then stopped before entry with `PE32 load: unresolved PE import: OLEAUT32.dll!#4` (`SysAllocStringLen`), exit code `1` and empty standard output. [VariantCopy control](tests/test_variant_cli.py) · [Windows comparison](https://github.com/che5ya/Rift86/actions/runs/47611267721)

On Surface RT (Windows RT 8.1, ARM, build 6.3.9600), the `c5bb2dd` runner built with clang 23.1.3 printed `42`, `43` and `44` for the resource, relocation and VariantCopy controls. All three runs exited with code `0` and empty standard error. The VariantCopy control checked that the destination held the source's 32-bit integer and that the source retained its type and value. The same 7-Zip exited with code `1` and empty standard output at `OLEAUT32.dll!#4` (`SysAllocStringLen`) before guest entry.

The bridge resolves `OLEAUT32.dll!#4` (`SysAllocStringLen`) and the same function by name. It copies the requested number of UTF-16 code units, including embedded NULs, into guest memory. A four-byte prefix stores the length in bytes. The BSTR points to the first code unit, and a trailing NUL follows the data. The loader reserves up to 64 KiB between the image and stack for these strings. Freed space can be reused, and unloading the image releases the entire area. At `ab32de8`, the Linux and Windows Server 2022 x64 (10.0.20348.5870) runners printed `42`, `43`, `44` and `45` for the four controls. Each exited with code `0` and empty standard error. Run directly on Windows, the i386 controls exited with codes `42`, `43`, `44` and `45` and no output. On both runners the unchanged 7-Zip stopped before guest entry with `PE32 load: unresolved PE import: OLEAUT32.dll!#2` (`SysAllocString`), exit code `1` and empty standard output. [BSTR control](tests/test_bstr_cli.py) · [Windows comparison](https://github.com/che5ya/Rift86/actions/runs/47612619943)

On Surface RT (Windows RT 8.1, ARM, build 6.3.9600), the same four controls printed `42`, `43`, `44` and `45` with the `ab32de8` runner. Each exited with code `0` and empty standard error. The BSTR control verified that the copy of `한`, U+0000 and `글` retained its six-byte length, contents and trailing NUL after the source changed. The 7-Zip 25.01 loader run stopped at `OLEAUT32.dll!#2` (`SysAllocString`) before guest entry, with exit code `1` and empty standard output.

The bridge resolves `SysAllocString` by name or as `OLEAUT32.dll!#2`. This one-argument call copies UTF-16 input up to the first NUL. Null input returns NULL. For a nonnull empty string, a successful allocation returns a BSTR with byte length zero. The fifth control, `sysalloc-control.exe`, checks both cases and an independent copy of three UTF-16 code units (U+0100, 한 and A). At `09469f5`, the Linux and Windows Server 2022 x64 (10.0.20348.5870) runners printed `42`, `43`, `44`, `45` and `46` for the five controls. Each exited with code `0` and empty standard error. The unchanged 7-Zip stopped on both runners before guest entry with `PE32 load: unresolved PE import: OLEAUT32.dll!#6` (`SysFreeString`), exit code `1` and empty standard output. Run directly on Windows, the i386 controls exited with codes `42` through `46` and no output, and 7-Zip completed archive creation (`a`) and extraction (`x`). [Control executable generator](tests/test_bstr_cli.py) · [Windows comparison](https://github.com/che5ya/Rift86/actions/runs/47616153574)

On Surface RT (Windows RT 8.1, ARM, build 6.3.9600), the `09469f5` runner built with clang 23.1.3 printed `42`, `43`, `44`, `45` and `46` for the five controls. All five passed with exit code `0` and empty standard error. The original `7za.exe` stopped before guest entry at `OLEAUT32.dll!#6` (`SysFreeString`). The runner exited with code `1` and empty standard output.

The bridge accepts `SysFreeString` by name or as `OLEAUT32.dll!#6`. The sixth control, `sysfree-control.exe`, passes NULL, then releases a 20,000-code-unit allocation and makes another of the same size. It checks that a second, still-live BSTR retains its byte length and contents throughout. The two large requests together exceed the runner’s 64 KiB BSTR allocation area. At `e459ec2`, the Linux and Windows Server 2022 x64 (10.0.20348.5870) runners printed `42` through `47` for the six controls. Each exited with code `0` and empty standard error. On both runners the unchanged 7-Zip exited with code `1` and empty standard output before guest entry. Its diagnostic was `PE32 load: unresolved PE import: OLEAUT32.dll!#7` (`SysStringLen`). Run directly on Windows, the i386 controls exited with codes `42` through `47` and no output. Native 7-Zip returned `0` for archive creation and extraction, and the restored paths and file hashes matched the inputs. [SysFreeString control](tests/test_sysfree_cli.py) · [Windows comparison](https://github.com/che5ya/Rift86/actions/runs/47624284516)

On Surface RT (Windows RT 8.1, ARM, build 6.3.9600), the `e459ec2` runner built with clang 23.1.3 printed `42` through `47` for the six controls. Each exited with code `0` and empty standard error. The original 7-Zip 25.01 stopped before guest entry at `OLEAUT32.dll!#7` (`SysStringLen`), with exit code `1` and empty standard output.

## Building and testing the host adapter

The Linux tests use GNU Make, a C11 compiler and Python 3. The guest function reads two 32-bit stack arguments, adds them and returns. The checks include the result in EAX, the stack pointer after RET, the carry and zero flags for an addition that wraps to zero, and the guest address and opcode of an unsupported instruction. For a native comparison on Linux with 32-bit x86 execution support, run `make test-native`. The `test` target also exercises the exported Win86emu calls.

`make adapter` builds the Linux shared library `build/libx86_emu.so`. To call a guest function through its Win86emu entry points, use this sequence.

1. Call `EmuInitialize()`. Place the guest image in the first `image_size` bytes of a writable buffer. Leave room above it for nine DWORDs below the four-byte-aligned stack top.
2. On the calling thread, bind the buffer with `r86_win86_bind(base, bytes, size, image_size)` and check that it returns 1. Keep the buffer alive while bound. The guest sees a contiguous address range starting at `base`.
3. Pass the **guest address** of the function to `EmuExecute(entry, count, ...)`, followed by its argument count and zero to eight `DWORD` values. On a balanced return, the adapter restores the guest stack pointer and returns EAX. A zero result can also indicate failure. Check `r86_win86_last().result.status` on the same thread. A completed call reports `R86_RETURNED`.
4. Call `r86_win86_unbind()` on that thread before reusing or releasing the buffer. [Win86emu entry points](src/x86emul.h) · [Memory binding and diagnostics](src/win86_adapter.h)

## Cross-building the ARM32 adapter

Run `make adapter-arm` with `armv7-w64-mingw32-clang` on PATH, or set `ARM_CC` to its full path. Use GNU Make 4.3 or later. The target produces `build/x86_emu.dll` and its import library `build/libx86_emu.dll.a` for ARM callers. With the LLVM-MinGW 20261006 UCRT toolchain, the DLL was verified as PE32/ARMNT, with Windows subsystem version 6.3 and the exports `EmuInitialize` and `EmuExecute`. The DLL imports KERNEL32 and UCRT APIs. Use `make runner-arm` to link the ARM32 console runner `build/rift86-run.exe` to this DLL. At commit `22e719b`, the maintainer ran `rift86-run.exe return42.exe` on a Surface RT running Windows RT 8.1 (6.3.9600). The runner printed `42` and exited with status `0`. This guest uses no Win32 imports.

## License and contributions

The MIT License covers original Rift86 code and documentation. mamaich permits use of his Win86emu source with his copyright notice retained. Other contributors’ work retains its applicable terms. [mamaich’s source release discussion](https://xdaforums.com/t/beta-win86emu-running-x86-apps-on-winrt-devices.2095934/post-49948525) · [MIT License](LICENSE) · [Contributor instructions](AGENTS.md)
