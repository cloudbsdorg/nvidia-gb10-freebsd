#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
# Scan tracked paths and the contents of both the index and working tree.

exec python3 -I - <<'PY'
from io import BytesIO
from ipaddress import IPv6Address, AddressValueError
from pathlib import Path
import os
import re
import subprocess
import sys

# Narrow inventory prefixes catch new numbered hosts without matching products.
host = r"(?<![a-z0-9])(?:am[p]|freede[v]|dg[x])[0-9]{3}(?![a-z0-9])"
record = r"(?<![a-z0-9])(?:[j]ournal|lessons-[p]ending|work[-_ ]records?)\.md\b"
home = r"[/]home[/]"
octet = r"(?:25[0-5]|2[0-4][0-9]|1[0-9]{2}|[1-9]?[0-9])"
ipv4 = (
    r"(?<![0-9.])(?:10\." + octet + r"|172\.(?:1[6-9]|2[0-9]|3[01])"
    r"|192\.168)\." + octet + r"\." + octet + r"(?![0-9]|\.[0-9])"
)
private_v6 = re.compile(r"(?<![0-9a-f:])f[cd][0-9a-f]{2}:[0-9a-f:.]+", re.I)
# Issue bookkeeping and local display setup notes do not belong in published text.
ticket_key = r'"ticket[s]?"\s*:'
track = r"\b[T]rack +#[0-9]+\b"
site_display_config = r"\b[0-9]{2}-[c]loudbsd-nvidia\.conf\b"
named_display_check = r"\b[A-Z][a-z]+ checks the pictur[e]\b"
public_patterns = re.compile("|".join((
    host, record, home, ipv4, ticket_key, track, site_display_config,
    named_display_check,
)), re.I)


def matches(text):
    if public_patterns.search(text):
        return True
    for candidate in private_v6.findall(text):
        try:
            IPv6Address(candidate.rstrip("."))
        except AddressValueError:
            continue
        return True
    return False


def check_patterns():
    samples = (
        "am" + "p123",
        "jour" + "nal.md",
        "/ho" + "me/sample",
        "192." + "168.21.34",
        "fd12:" + "3456::1",
        '"tick' + 'ets": [1234]',
        "Tra" + "ck #1234",
        "50-cloud" + "bsd-nvidia.conf",
        "Sample checks the pic" + "ture",
    )
    for number, sample in enumerate(samples, 1):
        if not matches(sample):
            raise ValueError(f"pattern control {number} did not match")
    print(f"public tree scan: {len(samples)} pattern controls passed")


def indexed_files(root):
    filenames = subprocess.check_output(["git", "-C", root, "ls-files", "--stage", "-z"])
    entries = []
    for entry in filter(None, filenames.split(b"\0")):
        metadata, pathname = entry.split(b"\t", 1)
        mode, oid, stage = metadata.split()
        if stage != b"0":
            raise ValueError("unmerged index entry: " + os.fsdecode(pathname))
        if mode != b"160000":
            entries.append((os.fsdecode(pathname), oid))

    blobs = BytesIO(subprocess.check_output(
        ["git", "-C", root, "cat-file", "--batch"],
        input=b"".join(oid + b"\n" for _, oid in entries)))
    for name, oid in entries:
        actual_oid, kind, size = blobs.readline().split()
        if actual_oid != oid or kind != b"blob":
            raise ValueError("invalid blob for " + name)
        contents = blobs.read(int(size))
        if blobs.read(1) != b"\n":
            raise ValueError("incomplete blob for " + name)
        yield name, contents


def worktree_bytes(path):
    if path.is_symlink():
        return os.fsencode(os.readlink(path))
    try:
        return path.read_bytes()
    except FileNotFoundError:
        return None


def scan_contents(name, contents, source):
    failures = 0
    for number, line in enumerate(contents.splitlines(), 1):
        if matches(line.decode("utf-8", errors="replace")):
            print(f"{name}:{number}: disallowed name, path or address ({source})")
            failures += 1
    return failures


def scan():
    root = Path(os.fsdecode(subprocess.check_output(
        ["git", "rev-parse", "--show-toplevel"]).rstrip(b"\n")))
    failures = 0
    for name, indexed in indexed_files(root):
        if matches(name):
            print(f"{name}: disallowed name or address in tracked path")
            failures += 1
        failures += scan_contents(name, indexed, "index")
        working = worktree_bytes(root / name)
        if working is not None and working != indexed:
            failures += scan_contents(name, working, "working tree")
    return failures

try:
    check_patterns()
    failures = scan()
except (OSError, ValueError, subprocess.CalledProcessError) as error:
    sys.exit(f"public tree scan failed: {error}")
print(f"public tree scan: {failures} matches")
sys.exit(bool(failures))
PY
