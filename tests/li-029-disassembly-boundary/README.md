<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# Disassembly: Allow instructions ending at the last byte of storage

Accept the two-byte 0700 instruction at the end of storage and report an
addressing exception for a four-byte instruction starting at the same
location.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-029-disassembly-boundary/console_repro.py /path/to/installed/bin/herclin
```

The runner creates a disposable S/370 configuration without guest media. Run with Python assertions enabled.
