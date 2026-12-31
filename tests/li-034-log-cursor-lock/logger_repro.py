#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dezota LLC
"""Exercise log_read or cursor publication from a Hyperion logger.c."""
# The extracted Hyperion source retains its original notices and QPL terms.
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def publication(contents):
    # Extract the actual writer lock sequence. Omit only the hardcopy sink.
    hardcopy = contents.index("            /* Write log data to hardcopy file */")
    start = contents.rindex("        obtain_lock( &logger_lock );", 0, hardcopy)
    sink_end = contents.index("                    logger_logfile_write( pLeft, nLeft );\n            }", hardcopy)
    sink_end = contents.index("\n", sink_end) + len("\n            }")
    notify = contents.index("            broadcast_condition( &logger_cond );", sink_end)
    end = contents.index("        release_lock( &logger_lock );", notify) + len("        release_lock( &logger_lock );")
    return contents[start:hardcopy] + contents[sink_end:end] + "\n"


def run(case, source):
    contents = source.read_text()
    extract, include, fixture_name = {
        "publication": (publication, "logger_publish.inc", "logger_publish_harness.c"),
    }[case]
    fixture = Path(__file__).with_name(fixture_name)
    with tempfile.TemporaryDirectory(prefix="hyperion-logger-repro-") as temporary:
        root = Path(temporary)
        (root / include).write_text(extract(contents))
        binary = root / "logger-repro"
        subprocess.run([
            os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
            "-UNDEBUG", "-fsanitize=address,undefined", "-I", root, fixture, "-o", binary,
        ], check=True, timeout=30)
        subprocess.run([binary], check=True, timeout=10)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logger_c", type=Path)
    options = parser.parse_args()
    run("publication", options.logger_c)
