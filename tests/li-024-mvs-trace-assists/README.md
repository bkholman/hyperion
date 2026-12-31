<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# S/370: Correct MVS trace records and FRR handling

Exercise six trace layouts, wrap, suppression, translated access,
concurrent allocation and full-stack ADD FRR.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-024-mvs-trace-assists/run.py /path/to/configured/build
```

Use an installed Autotools build with shared libraries and the original build directory.

Checks all six S/370 MVS trace record layouts, ring wrap, suppression, translated access and concurrent allocation, and checks the full-stack ADD FRR branch with and without prefix relocation. The trace fixture replaces the clock with a fixed value and catches program interruptions in-process.
