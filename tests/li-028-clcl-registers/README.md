<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# CLCL: Correct operand updates for aliased and empty pairs

Check the final address after a restarted comparison with the same pair
twice. Check two zero lengths with nonzero high address bytes.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
cd tests/li-028-clcl-registers
/path/to/installed/bin/herclin -f native.cnf -r clcl.rc
```

**S/370 CLCL register updates** (`clcl.rc`). The first comparison uses the
  same pair for both operands and runs long enough to exercise
  partial completion and instruction restart. At X'320' the final pair
  must read `00010400 00000000`, reflecting all X'10000' bytes. The
  unmodified build advances only to X'8900' and reports zero remaining length. The second comparison uses zero-length
  fields. Its result at X'330' must read `00000500 00000000 00000600 00000000`.
  The unmodified build retains the address high bytes X'AA' and X'BB'.
