<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# Control: Correct prefixing, translation and storage key access

Verify key merging, prefixing, SAC, SSAR, linkage exceptions and implicit
tracing.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-025-storage-keys-and-prefix/run.py /path/to/configured/build
```

Use an installed Autotools build with shared libraries and the original build directory.

Tests overlapping 2 KiB and 4 KiB keys and prefixed SSKE, SPX address masking, SAC modes, reserved bits in SSAR and PC tables, and one implicit SSAR trace record. Uses an isolated program-interruption callback. PC/PT trace recording, secondary-space trace addressing and trace contention need dedicated cases.
