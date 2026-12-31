<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# Interrupts: Preserve BC low storage and prioritize the interval timer

Check the fields saved during basic and extended control interruptions and
the order of simultaneous timer and external call requests.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-021-interval-timer/run.py /path/to/configured/build
```

Use an installed Autotools build with shared libraries and the original build directory.

BC interval delivery preserves the unused interrupt fields, while EC delivery writes the code and clears the source address. When enabled and pending together, the interval timer precedes an external call and leaves the call pending. This uses the actual interruption path and PSW save.
