<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# Logger: Publish the cursor and wrap flag under the reader lock

Check lock ownership at cursor, wrap and notification operations on
ordinary, wrapping and post-wrap writes.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-034-log-cursor-lock/logger_repro.py logger.c
```

Use a C compiler with AddressSanitizer and UndefinedBehaviorSanitizer. The fixture extracts the relevant source and models locking and notifications deterministically. It does not test concurrent access to returned buffer contents.
