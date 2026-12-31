<!-- Copyright (c) 2026 Dezota LLC. SPDX-License-Identifier: MIT -->
# 3390 WRITE CKD capacity regression

Build and install Hyperion with its standard Autotools process. The fixture
requires System/370 support, shared libraries, and zlib support for CCKD. Run
from the source root after installation:

```sh
python3 tests/ckd-3390-capacity/verify.py \
  --build /path/to/configured-hyperion-build \
  --install /path/to/installation-prefix \
  --repeat 2
```

The test uses the configured Makefile's compiler and include flags and
links the fixture against the installed Hercules libraries. Use an
installation with the libraries in `lib/` and utilities in `bin/`.
The fixture reports the loaded libraries. The runner checks their paths
and prints their SHA-256 digests.

The test generates a two-cylinder 3390 image and a compressed copy. A
System/370 channel program seeks to a track, searches for the preceding
record, and issues a full-length WRITE CKD. The record layouts occupy
1,739 cells without a key, 1,749 cells with a key, and 1,750 cells with a
key. The cell counts include R0 and use the IBM 3390 Reference Summary
(GX26-4577) calculation. Each layout runs on raw and compressed media,
with SLI clear and set.

The first two layouts must end normally. The 1,750-cell write must
return unit check and Invalid Track Format sense. The runner reopens
each image and compares all decoded tracks against the expected result.
On pristine Hyperion e4b3c8b8, the over-capacity cases end normally,
which the fixture reports as a failure.

The C fixture is licensed under the Q Public License 1.0. See
[`LICENSES/herclic.html`](../../LICENSES/herclic.html). The Python
runner and these instructions are licensed under the [MIT License](LICENSE-MIT.txt).
