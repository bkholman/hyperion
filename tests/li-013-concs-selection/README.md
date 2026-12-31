<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# CONCS: Disconnect the caller when selection fails

Check connection state and condition codes after an invalid S/370 channel-
set selection.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-013-concs-selection/test_channel_selection.py --build /path/to/build --source . --install /path/to/install --expect H-005
```

Use an installed Autotools build. The runner compiles channel.c and io.c with synthetic CPU and device state. It checks the other two cases against upstream behavior. Omit --expect to check the original behavior of all three.
