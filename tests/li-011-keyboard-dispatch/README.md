<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# herclin: Preserve pending commands and the last line at EOF

Check the order of the first three distinct register edits and clean
shutdown on a final quit without a newline. Separately simulate a command
arriving as the timed wait expires.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-011-keyboard-dispatch/console_repro.py keyboard /path/to/installed/bin/herclin
python3 tests/li-011-keyboard-dispatch/console_repro.py keyboard-timeout herclin.c
```

Run with assertions enabled and a C compiler. The second test extracts the dispatch loop and simulates publication at timeout. The first tests command order and EOF on a running instance.
