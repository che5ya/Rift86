# Rift86

**English (reference edition)** · [한국어](README.ko.md)

Rift86 is a user-mode x86 emulator and Win32 compatibility runtime in development for legacy Windows desktop applications on ARM32 Windows, starting with Surface RT.

## What Rift86 aims to run

The first target is the original Surface RT (Tegra 3) running Windows RT 8.1, already configured to run third-party desktop software. The plan is to load a 32-bit x86 Windows executable, interpret its instructions, and pass supported Win32 calls to Windows RT. A guest Windows installation is unnecessary.

A useful first milestone is a small x86 app that writes a file, receives a callback from Windows, and exits with the expected result on the tablet. After that, candidates include extracting an archive with 7-Zip and editing Korean text in Notepad2. These are planned tests. The initial package contains documentation and a license. Executable builds and device results are future milestones. [Roadmap](ROADMAP.md)

## Origins and removed components

Rift86 is an independent project inspired by **Win86emu**, originally written by **mamaich**. Win86emu demonstrated that Windows RT could run x86 desktop software by combining CPU emulation with calls to native Windows APIs. [Original XDA discussion](https://xdaforums.com/t/beta-win86emu-running-x86-apps-on-winrt-devices.2095934/) · [Preserved Win86emu source](https://github.com/MakiseKurisu/Win86emu)

**The DOSBox and Bochs code and configuration files used by Win86emu have been removed from the Rift86 distribution.** The initial package was assembled from an empty source tree. It contains no upstream source files, engine DLLs, registry settings, installers, or source archives. Rift86 will implement its CPU engine, PE loader, and Win32 bridge independently from published specifications and tests.

## License and contributions

The MIT License covers original Rift86 code and documentation. The Win86emu links above credit the author and identify the historical project. [MIT License](LICENSE) · [Contributor instructions](AGENTS.md)
