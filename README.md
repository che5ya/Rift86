# Rift86

**English (reference edition)** · [한국어](README.ko.md)

Rift86 is a user-mode x86 emulator and Win32 compatibility runtime in development for legacy Windows desktop applications on ARM32 Windows, starting with Surface RT.

## What Rift86 aims to run

The first target is the original Surface RT (Tegra 3) running Windows RT 8.1, already configured to run third-party desktop software. The plan is to load a 32-bit x86 Windows executable, interpret its instructions, and pass supported Win32 calls to Windows RT. A guest Windows installation is unnecessary.

On the tablet, the first application tests will write a file, receive a Windows callback and check the exit code. Later candidates include extracting an archive with 7-Zip and editing Korean text in Notepad2. [Roadmap](ROADMAP.md)

## Starting code and engine replacement

Rift86 starts from **mamaich’s Win86emu** and **satouhinata1’s unmerged PR #2**. Win86emu provides the starting code for PE loading, Win32 calls and callbacks. The PR adds instruction handlers, host tests and build changes. When incorporating a file from either revision, we record its origin, terms and dependencies. [Win86emu at 71c723f](https://github.com/MakiseKurisu/Win86emu/tree/71c723fcab44d5aae3b6b3c86c87154ad3c4abb5) · [PR #2](https://github.com/MakiseKurisu/Win86emu/pull/2) · [Provenance inventory](PROVENANCE.md)

The upstream dispatcher loads DOSBox and Bochs engine DLLs. Rift86 will replace that execution path and exclude both engines’ code, tables, binaries and settings from its builds and releases. The replacement implements the x86 instructions applications need using published CPU specifications and native x86 results.

## Running the first host test

From the repository root, run `make test` with a C compiler and Make. The guest function reads two 32-bit stack arguments, adds them and returns. The checks include the result in EAX, the stack pointer after RET, the carry and zero flags for an addition that wraps to zero, and the guest address and opcode of an unsupported instruction. For a native comparison on Linux with 32-bit x86 execution support, run `make test-native`. Surface RT application tests are a later milestone.

## License and contributions

The MIT License covers original Rift86 code and documentation. Upstream contributions retain their applicable terms and attribution. [mamaich’s source release discussion](https://xdaforums.com/t/beta-win86emu-running-x86-apps-on-winrt-devices.2095934/page-20#post-49948525) · [MIT License](LICENSE) · [Contributor instructions](AGENTS.md)
