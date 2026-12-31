<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# HFP: Correct product, rounding and characteristic handling

Check LDXR, MXDR, LXER, two MYHR cases and cancellation in MAER. Compare
register bits, interruption state and completion.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-019-hex-float/probe_float.py /path/to/installed/bin/hercules
```

Each of the six cases must print PASS. Use --output with a new directory to retain console logs.
