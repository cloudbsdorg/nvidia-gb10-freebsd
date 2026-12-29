# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Compare a flat kernel handoff with its BSD manifest, optionally copying it."""

import argparse
import hashlib
import os
import re
import stat
import sys
from pathlib import Path


def verify(directory, manifest, destination, source_aliases):
    expected = {}
    digest_width = hashlib.sha256().digest_size * 2
    for line in Path(manifest).read_text(encoding="ascii").splitlines():
        match = re.fullmatch(r"SHA256 \(\./kernel/([A-Za-z0-9_+.-]+)\) = ([0-9a-f]+)", line)
        if not match or len(match[2]) != digest_width:
            raise ValueError("invalid SHA256 entry")
        name, digest = match.groups()
        if name in expected or name in (".", ".."):
            raise ValueError(f"invalid or duplicate name {name}")
        expected[name] = digest
    if "kernel" not in expected:
        raise ValueError("missing kernel")
    if destination:
        destination.mkdir()
    fd = os.open(directory, os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        if set(os.listdir(fd)) != expected.keys():
            raise ValueError(f"missing or unexpected files in {directory}")
        for name, digest in expected.items():
            entry = name
            if source_aliases and stat.S_ISLNK(os.stat(name, dir_fd=fd, follow_symlinks=False).st_mode):
                # FreeBSD installs module aliases such as if_igb.ko -> if_em.ko.
                entry = os.readlink(name, dir_fd=fd)
                if entry not in expected or name == "kernel":
                    raise ValueError(f"unsafe alias {name}")
            if not stat.S_ISREG(os.stat(entry, dir_fd=fd, follow_symlinks=False).st_mode):
                raise ValueError(f"not a regular file: {name}")
            flags = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK
            with os.fdopen(os.open(entry, flags, dir_fd=fd), "rb") as source:
                data = source.read()
            if hashlib.sha256(data).hexdigest() != digest:
                raise ValueError(f"wrong SHA256 for {name}")
            if destination:
                with (destination / name).open("xb") as target:
                    target.write(data)
                    os.fchmod(target.fileno(), 0o444)
    finally:
        os.close(fd)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-aliases", action="store_true")
    parser.add_argument("directory", type=Path)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("destination", type=Path, nargs="?")
    try:
        verify(**vars(parser.parse_args()))
    except (OSError, ValueError) as error:
        sys.exit(f"kernel manifest mismatch: {error}")
