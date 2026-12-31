<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# Disassembly: Select E502 and E50A names by architecture

Disassemble the same two encodings in both modes and compare mnemonics and
descriptions.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
cd tests/li-030-architecture-disassembly
/path/to/installed/bin/herclin -f native.cnf -r disasm.rc
```

**Architecture-specific disassembly** (`disasm.rc`). The first listing
  must show `FIX PAGE` for E502 and `TRACE INITIAL SRB DISPATCH` for E50A.
  The z/Architecture listing must continue to show `STRAG` and `MVCRL`.
  The unmodified build uses the z/Architecture names in both listings.
