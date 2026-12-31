<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# S/370: Honor a wait PSW installed at a breakpoint

Stop at a breakpoint, install a disabled wait and resume. Check both the
reported wait address and the untouched register sentinel.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-031-parked-wait/console_repro.py /path/to/installed/bin/herclin
```

The runner creates a disposable S/370 configuration without guest media. Run with Python assertions enabled.
