#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright 2026 Dezota LLC

"""Build and run a regression against a configured Hyperion tree."""

from argparse import ArgumentParser
from pathlib import Path
import shlex
import subprocess
import tempfile


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="Configured Hyperion build directory")
    parser.set_defaults(case="025")
    parser.add_argument("vector", nargs="*")
    args = parser.parse_args()
    build = args.build.resolve()
    case = Path(__file__).resolve().with_name(f"LI-{args.case}.c")
    with tempfile.TemporaryDirectory(prefix="hyperion-regression-") as scratch:
        scratch = Path(scratch)
        recipe = scratch / "inputs.mk"
        recipe.write_text("inputs:\n\t@printf '%s\\n' '$(COMPILE)' '$(abs_srcdir)'\n")
        command, source = subprocess.check_output(
            ["make", "-s", "-f", "Makefile", "-f", recipe, "inputs"], cwd=build,
            text=True,
        ).splitlines()
        libraries = build / ".libs"
        output = scratch / "regression"
        units = {
            "025": ("control.c", "dat.c", "vstore.c", "inline.c"),
        }
        subprocess.run(
            [*shlex.split(command), "-UNDEBUG", "-O2", str(case),
             *(str(Path(source) / unit) for unit in units.get(args.case, ())),
             "-L", libraries, "-Wl,-rpath," + str(libraries),
             "-lherc", "-lhercd", "-lhercs", "-lhercu", "-o", output],
            cwd=build, check=True,
        )
        vectors = args.vector
        if not vectors:
            vectors = {
                "025": ["keys", "prefix", "sac", "ssar", "linkage", "trace"],
            }[args.case]
        failed = False
        for vector in vectors:
            result = subprocess.run([output, *(() if vector is None else (vector,))],
                                    cwd=scratch, timeout=20)
            label = f"LI-{args.case}" + (f" {vector}" if vector is not None else "")
            if result.returncode:
                failed = True
                print(f"{label}: FAIL ({result.returncode})", flush=True)
            else:
                print(f"{label}: PASS", flush=True)
        raise SystemExit(int(failed))


if __name__ == "__main__":
    main()
