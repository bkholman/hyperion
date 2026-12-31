<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# BFP and DFP: Correct conversions and floating-point control signaling

Check CFEBR with and without inexact suppression, MAEBR NaN selection,
reserved rounding in LEDBR and quantum signaling in LFAS and SFASR.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-020-floating-point-control/probe_float.py /path/to/installed/bin/hercules
```

Each of the six cases must print PASS. Use --output with a new directory to retain console logs.
