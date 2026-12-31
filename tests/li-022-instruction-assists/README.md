<!-- Copyright 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# Instruction assists: Preserve operand and parameter block state

Exercise PRNO seed and generate with a known answer and compare output,
guards, registers and parameter block counters. Other instruction families
are outside this test.

Run from the repository root on macOS arm64, first with a build of the
test commit and then with a fresh build of the fix. Use the same build
for the source files, libraries and programs under test.

```sh
python3 tests/li-022-instruction-assists/run.py /path/to/configured/build
```

Use an installed Autotools build with shared libraries and the original build directory.

Executes z/Architecture B93C seed and generate through the built dyncrypt module. Checks the fixed SHA-512 Hash_DRBG output, unchanged address operands, exhausted output length, memory guards, byte count and reseed counter. Supply `--module /path/to/dyncrypt.so` to test a recompiled module over an unchanged core. Other instructions and PRNO continuation need independent cases.
