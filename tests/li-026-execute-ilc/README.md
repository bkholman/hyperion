<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# S/370: Retain the EX instruction length on interruption

Compare the BC and EC interruption records when EX selects an invalid ADR
register pair.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
cd tests/li-026-execute-ilc
/path/to/installed/bin/herclin -f native.cnf -r ilc.rc
```

**S/370 BC-mode program old PSW** (`ilc.rc`). EX at X'200' executes an ADR
  encoding with an odd floating-point register. The specification exception
  must store `00000006 80000204` at X'28'. The high two bits of the second
  word encode the four-byte EX. The unmodified build stores
  `00000006 40000204`, which encodes a two-byte instruction. Both builds store EC-mode old PSW
  `00080000 00000204` at X'28' and interruption information `00040006`
  at X'8C'.
