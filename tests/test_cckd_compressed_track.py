#!/usr/bin/env python3
# MIT License
#
# Copyright (c) 2026 Dezota LLC
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in all
# copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
# SOFTWARE.

"""Check that CCKD and CCKD64 preserve a 37-byte zlib track and its empty neighbor."""

import argparse
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import zlib


CYLINDER = 23
HEAD = 0
NULL_TRACK_LENGTH = 37
PAYLOAD = b"A" * 800


def run(binary, *args, cwd):
    result = subprocess.run(
        [str(arg) for arg in (binary, *args)],
        cwd=cwd,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        timeout=60,
    )
    if result.returncode:
        output = result.stdout.decode(errors="replace").strip()
        raise RuntimeError(f"{binary.name} exited {result.returncode}\n{output}")


def read_at(stream, offset, length):
    stream.seek(offset)
    data = stream.read(length)
    if len(data) != length:
        raise RuntimeError(f"Expected {length} bytes at offset {offset}, got {len(data)}")
    return data


def make_source(initializer, source):
    run(initializer, source, "3390", "TEST01", "25", cwd=source.parent)
    with source.open("r+b") as disk:
        header = read_at(disk, 0, 16)
        if header[:8] != b"CKD_P370":
            raise RuntimeError("Expected an uncompressed CKD device header")
        heads, stride = struct.unpack_from("<II", header, 8)
        if (heads, stride) != (15, 56832):
            raise RuntimeError(f"Unexpected 3390 geometry: {heads} heads, stride {stride}")

        track_number = heads * CYLINDER + HEAD
        offset = 512 + track_number * stride
        record_zero = read_at(disk, offset, 21)
        neighbor = read_at(disk, offset + stride, NULL_TRACK_LENGTH)
        count = struct.pack(">HHBBH", CYLINDER, HEAD, 1, 0, len(PAYLOAD))
        # This legal track has one data record followed immediately by EOT.
        # The zlib image plus its 5-byte header has the same length as a
        # format-0 null track, even though it contains a populated record.
        track = record_zero + count + PAYLOAD + b"\xff" * 8
        if 5 + len(zlib.compress(track[5:])) != NULL_TRACK_LENGTH:
            raise RuntimeError("Python zlib did not produce the 37-byte fixture")
        disk.seek(offset)
        disk.write(track)
    return track_number, offset, stride, track, neighbor


def check(binary, source, fixture, variant, width, entry_size, magic):
    track_number, offset, stride, track, neighbor = fixture
    compressed = source.parent / f"{variant}.cckd"
    restored = source.parent / f"{variant}-restored.ckd"
    run(binary, "-q", "-z", "-o", variant, source, compressed, cwd=source.parent)
    run(binary, "-q", "-o", "CKD", compressed, restored, cwd=source.parent)

    # Verify zlib storage directly so that an uncompressed fallback cannot
    # pass the regression simply by surviving the round trip.
    with compressed.open("rb") as disk:
        if read_at(disk, 0, 8) != magic:
            raise RuntimeError(f"Expected {magic.decode()} output")
        order = "big" if read_at(disk, 515, 1)[0] & 0x02 else "little"
        group, slot = divmod(track_number, 256)
        table = int.from_bytes(read_at(disk, 1024 + group * width, width), order)
        if table in (0, (1 << (width * 8)) - 1):
            raise RuntimeError("Target level-2 table is missing")
        entry = read_at(disk, table + slot * entry_size, width + 2)
        position = int.from_bytes(entry[:width], order)
        length = int.from_bytes(entry[width:], order)
        if position in (0, (1 << (width * 8)) - 1) or length != NULL_TRACK_LENGTH:
            raise RuntimeError(
                f"Expected a stored 37-byte track at C{CYLINDER}/H{HEAD}, "
                f"got level-2 position {position}, length {length}"
            )
        stored = read_at(disk, position, length)
        if stored[0] != 1:
            raise RuntimeError(f"Expected zlib compression byte 1, got {stored[0]}")
        if b"\x00" + stored[1:5] + zlib.decompress(stored[5:]) != track:
            raise RuntimeError("Stored zlib track differs from the original")

    with restored.open("rb") as disk:
        if read_at(disk, offset, len(track)) != track:
            raise RuntimeError("Restored populated track differs from the original")
        if read_at(disk, offset + stride, len(neighbor)) != neighbor:
            raise RuntimeError("Restored empty neighbor differs from the original")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", required=True, type=Path, help="Hyperion utility directory")
    args = parser.parse_args()
    utilities = args.bin.resolve()
    suffix = ".exe" if sys.platform == "win32" else ""

    with TemporaryDirectory(prefix="cckd-track-") as scratch:
        source = Path(scratch).resolve() / "source.ckd"
        try:
            fixture = make_source(utilities / f"dasdinit{suffix}", source)
        except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
            print(f"FAIL fixture setup: {error}", file=sys.stderr)
            return 1

        failed = False
        for variant, name, width, entry_size, magic in (
            ("CCKD", "dasdcopy", 4, 8, b"CKD_C370"),
            ("CCKD64", "dasdcopy64", 8, 16, b"CKD_C064"),
        ):
            try:
                check(utilities / f"{name}{suffix}", source, fixture, variant,
                      width, entry_size, magic)
            except (OSError, RuntimeError, subprocess.TimeoutExpired, zlib.error) as error:
                print(f"FAIL {variant}: {error}", file=sys.stderr)
                failed = True
            else:
                print(f"PASS {variant}: preserved the 37-byte zlib track and empty neighbor")
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
