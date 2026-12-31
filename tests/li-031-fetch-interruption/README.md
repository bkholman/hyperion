<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# S/370: Correct the saved address after an instruction fetch fault

Fetch at the first address beyond 2 MiB. The program old PSW at offset 0x28
must read 00000005 40200002.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-031-fetch-interruption/console_repro.py /path/to/installed/bin/herclin
```

The runner creates a disposable S/370 configuration without guest media. Run with Python assertions enabled.
