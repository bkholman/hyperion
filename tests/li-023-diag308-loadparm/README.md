<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# DIAG 308: Preserve LOADPARM on STORE

Issue STORE twice with distinct buffers. Both must contain the same padded
EBCDIC value and the panel setting must remain unchanged.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
cd tests/li-023-diag308-loadparm
/path/to/installed/bin/herclin -f native.cnf -r loadparm.rc
```

**DIAG X'308' STORE** (`loadparm.rc`). The two invocations use distinct
  page-aligned buffers. Each must return 1 and place the EBCDIC bytes
  `C1C2C3F1 F2F34040` at buffer offset X'10'. A subsequent `loadparm` query
  must still report `ABC123`. The unmodified build returns 1 both times,
  writes eight EBCDIC spaces to each buffer and reports `||||||`.
