# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) 2026 REVYTECH, Inc.
"""Write a build manifest for a staged payload: the full source tip and the SHA-256 of the files that run.  The recorder of
the test-boot kit measures the same files before it runs anything and compares them with the manifest, so the roles and
the file selection here are the recorder's.

  build-manifest.py STAGEDIR TIP              the driver's build-manifest.json: modules = every *.ko below the stage,
                                              libraries = every *.so* in the stage directory, compiler =
                                              nvptx-compile (the classes the landing policy names for the driver)
  build-manifest.py --compiler STAGEDIR TIP   the compiler's compiler-manifest.json: compiler = nvptx-compile, runner =
                                              nvptx_card_runner, libraries = libcuda.so.1 and libnvrm.so.1

TIP is the full 40-digit commit the files are built from (of the driver for the first, of the compiler for the second).  A
payload built from a tree that is no commit passes a tip that is not one (staged-tree-<tree id>): the manifest is then
written, the run says so and can never become a card record.  The manifest goes to standard output.
"""
import hashlib
import json
import sys
from pathlib import Path

COMPILER = "nvptx-compile"
RUNNER = "nvptx_card_runner"
COMPILER_LIBRARIES = ("libcuda.so.1", "libnvrm.so.1")
EXIT_USAGE = 2


def measured(paths):
    """Name to lowercase SHA-256; two files of one name are an error (the record names files, not paths)."""
    result = {}
    for path in sorted(paths):
        if path.name in result:
            sys.exit("ambiguous file name: " + path.name)
        with path.open("rb") as stream:
            result[path.name] = hashlib.file_digest(stream, "sha256").hexdigest()
    return result


def manifest(stage, tip):
    stage = Path(stage)
    if not tip.strip():
        sys.exit("an empty tip")
    result = dict(tip=tip, modules=measured(stage.rglob("*.ko")), libraries=measured(stage.glob("*.so*")))
    if (stage / COMPILER).is_file():
        result["compiler"] = measured([stage / COMPILER])
    return result


def compiler_manifest(stage, tip):
    stage = Path(stage)
    if not tip.strip():
        sys.exit("an empty tip")
    return dict(tip=tip, compiler=measured([stage / COMPILER]), runner=measured([stage / RUNNER]),
                libraries=measured(stage / name for name in COMPILER_LIBRARIES))


def main(argv):
    args = argv[1:]
    build = manifest
    if args[:1] == ["--compiler"]:
        build, args = compiler_manifest, args[1:]
    if len(args) != 2:
        print("usage: build-manifest.py [--compiler] STAGEDIR TIP", file=sys.stderr)
        return EXIT_USAGE
    print(json.dumps(build(*args), sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
