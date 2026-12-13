# Rift86

English · [한국어](README.ko.md)

Rift86 runs selected 32-bit x86 Windows desktop applications on ARM32 Windows through an x86 interpreter and a Win32 compatibility runtime. Its first target is the original Surface RT running Windows RT 8.1, configured to run third-party desktop software.

## Start here

Open `Rift86.exe` from the extracted ARM32 launcher package, then select a 32-bit x86 executable. Use Recent runs to relaunch an app or review its log. The launcher uses WinForms on .NET Framework 4.8. English is the default, and Korean is available in Preferences. [Build and usage guide](docs/guide.md)

## Verified on Surface RT

| Application | Verified workflow |
| --- | --- |
| 7-Zip 25.01 (`7za.exe`) | Create, list, test and extract a 7z archive. Extracted files matched the original hashes. |
| Notepad2 4.2.25 | Open, edit, save and reopen a Korean text file. |
| SumatraPDF 3.1.2 | Open a PDF, navigate, zoom and reopen it. |

The Surface RT desktop trial also verified the SumatraPDF File menu, toolbar navigation and zoom, and opening a second PDF through the file picker.

[Detailed test results](docs/test-results.md) · [Roadmap](ROADMAP.md)

## Origins and license

Rift86 takes mamaich’s Win86emu and its upstream PR #2 as starting points and uses an independently implemented x86 interpreter. Original Rift86 contributions are MIT-licensed. Upstream notices and terms are retained. [Provenance](PROVENANCE.md) · [License](LICENSE) · [Contributing](AGENTS.md)
