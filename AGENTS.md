# Contributing to Rift86

English (canonical) · [한국어](AGENTS.ko.md) · [Roadmap](ROADMAP.md)

Rift86 targets 32-bit x86 desktop applications on the first-generation Surface RT running Windows RT 8.1. Use the roadmap to choose a small behavior that an application needs and that a test can demonstrate.

## Planning a change

- Before editing, put a short problem statement in the task or PR. Describe the observed behavior, a concrete example of the desired result, constraints, assumptions, and what can wait. For a design decision, compare two viable approaches and record why the chosen one fits Surface RT.
- Search the tree for each symbol whose contract will change. Read the files you will edit in full, then trace callers, callbacks, tests and build settings. Summarize the impact in one to three lines. For a calling-convention change, name both sides of the call and who restores the guest stack.
- Keep a PR small enough to review as one behavior change. Reproduce the issue, make the smallest working change and review the diff. If names or structure need improvement, refactor separately and rerun the same tests.

## Implementation and provenance

- Use mamaich’s Win86emu and the code proposed in upstream PR #2 as the starting points. For each file brought into Rift86, record its upstream path, revision, author or notice, applicable terms and dependencies in the [provenance inventory](PROVENANCE.md). Apply the MIT license to original Rift86 contributions and preserve upstream notices and terms. Include test fixtures in this review.
- Exclude code and tables derived from DOSBox or Bochs, including material embedded in other files. Check build targets, dynamic DLL loads, registry settings and the contents of archives for dependencies on either engine. Implement the required CPU behavior from architecture specifications and observed native x86 results. Record the relevant specification section or test case.
- For retained PE32 and Win32 code, use the public format and API documentation to verify behavior at the replacement engine boundary. Prefer small test programs whose source can ship with their expected results.

## Runtime code and diagnostics

- Keep CPU-state transitions explicit. Put file access, clocks, logging and native API calls at the host boundary so a test can replace them. Where a Win32 API exposes local time, test the time-zone and daylight-saving behavior it promises.
- For hand-written runtime code, use 300 lines per file, 50 per function, five parameters and cyclomatic complexity of ten as review thresholds. Split along responsibilities when that makes the code easier to follow. If a fixed Win32 signature or a declarative opcode table accounts for an overage, preserve its shape and explain the exception in the review.
- Check guest addresses, lengths and PE section ranges before reading or writing. Request only the host access a Win32 operation needs. Use structured diagnostics. Report failures with the guest instruction address and opcode or the unresolved DLL and symbol, as appropriate. Use synthetic data in fixtures and issue reports. Keep credentials and private application data out of diagnostics.

## Verification and review

After validating a major unit of work, commit it and push it to the agreed remote branch. Write commit messages in English and format the subject as `# TYPE - English summary`. Use `ADD`, `DELETE`, `RENAME` or `MERGE` for the type. If the type is unclear, ask the maintainer before committing.

- Cover new behavior with repeatable tests. For a fix, first make a regression test fail on the old code. Include a successful path and a specific failure in each end-to-end suite. For example, a file bridge test should check both the bytes read back and the error returned for a missing file.
- For changes that touch per-thread state, locks or retries, exercise the affected case explicitly. A nested Windows callback must restore the outer guest state, and a retried operation must respect its documented effect.
- Compare instruction results with the same input on native x86, including registers, memory and architecturally defined flags. For a bridge change, test arguments, stack balance and the return value. Exercise a callback when the affected API calls back into guest code.
- Record which checks ran on the development host and which ran on ARM32 hardware. For an application result, include the application version, the attempted action, the device and OS version, and the observed outcome. An untested hardware path stays marked as such.
- Document executable build and test commands once the corresponding targets exist. Until then, the roadmap describes planned checks. Update both language editions when a change affects the public instructions or project status.

Workflow reference · [golbin/AGENTS.md at the reviewed revision](https://github.com/golbin/AGENTS.md/blob/7b1706053b7690ce574000b9bb8185a8f9ac1efa/AGENTS.md).
