<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# STIDC: Honor the block multiplexer setting on a 3033

Check STIDC channel identifiers with the block multiplexer control bit
clear and set.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-013-stidc-channel-type/test_channel_selection.py --build /path/to/build --source . --install /path/to/install --expect H-007
```

Use an installed Autotools build. The runner compiles channel.c and io.c with synthetic CPU and device state. It checks the other two cases against upstream behavior. Omit --expect to check the original behavior of all three.
