# Contributing to Rift86

English (canonical) · [한국어](AGENTS.ko.md) · [Roadmap](ROADMAP.md)

Rift86 targets 32-bit x86 desktop applications on the first-generation Surface RT running Windows RT 8.1. Use the roadmap to choose a small behavior that an application needs and that a test can demonstrate.

## Implementation and provenance

- Implement the CPU core, PE32 loader and Win32 call bridge from architecture specifications, public API documentation and observations from programs you can run. Record the specification section or test case behind an observable behavior, especially where documentation leaves room for interpretation.
- Treat mamaich’s Win86emu as historical inspiration. Keep its source and patches outside the Rift86 implementation. Keep DOSBox and Bochs code, copied tables, engine settings, DLLs and archives out of source trees and release packages. Translating an existing implementation or regenerating it from its source carries its provenance forward.
- Apply the project’s MIT license to original contributions. Identify the source and license of any proposed third-party input, including test fixtures, before adding it. Prefer a small test program whose source can ship with its expected results.

## Verification and review

- Compare instruction results with the same input on native x86, including registers, memory and architecturally defined flags. For a bridge change, test arguments, stack balance and the return value. Exercise a callback when the affected API calls back into guest code.
- Record which checks ran on the development host and which ran on ARM32 hardware. For an application result, include the application version, the attempted action, the device and OS version, and the observed outcome. An untested hardware path stays marked as such.
- Document executable build and test commands once the corresponding targets exist. Until then, the roadmap describes planned checks. Update both language editions when a change affects the public instructions or project status.
