# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Build an ordered object list and substitute a mutant's affected units."""

import json
import os
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys


def compile_unit(unit, flags, directory):
    index, source = unit
    obj = directory / f"{index}.o"
    dep = obj.with_suffix(".d")
    subprocess.run(["cc", *flags, "-MMD", "-MF", dep, "-c", source,
                    "-o", obj], check=True)
    # The suite passes whitespace-separated source and include paths.
    paths = dep.read_text().replace("\\\n", " ").split()[1:]
    dependencies = [os.path.normpath(p) for p in paths]
    if source not in dependencies:
        raise ValueError(f"incomplete dependency file for {source}")
    return source, str(obj), dependencies


def prepare(directory, jobs, flags, sources):
    directory.mkdir()
    with ThreadPoolExecutor(max_workers=int(jobs)) as pool:
        units = list(pool.map(lambda unit: compile_unit(unit, flags, directory),
                              enumerate(sources)))
    (directory / "units").write_text(json.dumps(units))
    (directory / "objects").write_text("\n".join(obj for _, obj, _ in units))


def mutant(directory, original, copy, test, changes):
    inputs = []
    units = json.loads((directory / "units").read_text())
    if not any(source == test for source, _, _ in units):
        raise ValueError(f"unknown mutant test {test}")
    changed = set(changes)
    for source, obj, dependencies in units:
        if source.endswith("_test.c") and source != test:
            continue
        if test.endswith("/version_test.c") and source != test:
            continue
        if source.endswith("/chip_fixture.c") and not test.endswith("/chip_test.c"):
            continue
        if changed.intersection(dependencies):
            inputs.append(source.replace(original + "/", copy + "/"))
        else:
            inputs.append(obj)
    print(" ".join(inputs))


if __name__ == "__main__":
    action, path, *args = sys.argv[1:]
    if action == "prepare":
        jobs, *args = args
        split = args.index("--")
        prepare(Path(path), jobs, args[:split], args[split + 1:])
    elif action == "mutant":
        original, copy, test, *changes = args
        mutant(Path(path), original, copy, test, changes)
    else:
        sys.exit("unknown build action")
