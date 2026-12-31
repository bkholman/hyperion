<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# SLA and SLAK: Handle large counts and fixed-point overflow

Compare the results and condition codes for counts 31, 32 and 63, including
the distinct-register operation.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
cd tests/li-027-arithmetic-shifts
/path/to/installed/bin/herclin -f native.cnf -r shift.rc
```

**Arithmetic left shift** (`shift.rc`). SLA of X'FFFFFFFF' by 31 must
  leave X'80000000' and CC 1. SLA by 32 or 63 and SLAK by 32 must leave
  X'80000000' and CC 3. Each result is followed by a BC-mode BALR linkage
  word, whose first byte is X'50' for CC 1 and X'70' for CC 3. The
  unmodified build reports CC 1 in all four cases and incorrectly leaves
  X'FFFFFFFF' for both instructions at count 32.
