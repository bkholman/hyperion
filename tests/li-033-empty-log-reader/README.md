<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# Logger: Wait for data on a newly opened empty log

Check nonblocking reads, a spurious wake, a full first write, wrap and
shutdown.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-033-empty-log-reader/logger_repro.py logger.c
```

Use a C compiler with AddressSanitizer and UndefinedBehaviorSanitizer. The fixture extracts the relevant source and models locking and notifications deterministically. It does not test concurrent access to returned buffer contents.
