#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
# Scan tracked paths and the contents of both the index and working tree.

exec python3 -I - <<'PY'
from bisect import bisect_right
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
# Continuation lines can start with a diff prefix and a comment sign.
gap = r"(?:[ \t]|\r?\n[+\- ]?[ \t]*(?://|/\*|\*|#|>)?[ \t]*)"
# A label and its value: a space, or a colon or an equals sign.
label = r"(?:" + gap + r"|[:=])+"
number = r"[0-9]{3,5}\b"
labeled_ticket = (
    r"\b(?:tracks?|tickets?|issues?)\b(?:" + gap + r"|[:=])*(?:(?:no\.?|number)(?:"
    + gap + r"|[:=])+)?(?:\#" + gap + r"*)*[0-9]{3,}\b"
)
bare_ticket = r"(?<![\w&/#])\#" + number
named_skill = (
    r"(?<![\w.-])(?:freebsd-kmod-base-[t]oolchain|versions-as-[n]umbers|"
    r"domain-[l]ayout|project-makefile-[c]ontract|firmware-shipping-[p]olicy)(?![\w.-])"
)
skill_name = r"[a-z]+(?:-[a-z]+)+"
skill_note = r"\b(?:skills?" + label + skill_name + "|" + skill_name + gap + r"+skills?)\b"
memory_note = r"\bmemory" + gap + r"+(?:notes?\b|\#" + gap + r"*" + number + ")"
internal_review = (
    r"\b(?:merge|our|internal|previous|prior)" + gap + r"+reviews?\b|"
    r"\breviewer" + label + r"[a-z][0-9]*\b|"
    r"\breview" + label + r"(?:(?-i:[A-Z])[0-9]*|[0-9]+)\b"
)
# Hex colours with letters or six/eight digits and HTML numeric entities
# have distinct syntax. Qualified upstream bugs and links to external
# discussions retain their numbers so readers can locate them.
external_refs = re.compile(
    r"\b(?:FreeBSD PR|NVIDIA bug)\s+\#?[0-9]+\b"
    r"|\bdiscussion \#(?P<discussion>[0-9]+)\]\("
    r"https://github\.com/[\w.-]+/[\w.-]+/discussions/(?P=discussion)\)",
    re.I,
)
internal_patterns = re.compile(
    "|".join((labeled_ticket, bare_ticket, named_skill, skill_note,
              memory_note, internal_review)), re.I,
)
site_display_config = r"\b[0-9]{2}-[c]loudbsd-nvidia\.conf\b"
named_display_check = r"\b[A-Z][a-z]+ checks the pictur[e]\b"
public_patterns = re.compile("|".join((
    host, record, home, ipv4, ticket_key, site_display_config,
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


def internal_matches(text):
    # Preserve positions for the reported line of a multiline match.
    text = external_refs.sub(lambda match: " " * len(match[0]), text)
    return internal_patterns.finditer(text)


def check_patterns():
    samples = (
        "am" + "p123",
        "jour" + "nal.md",
        "/ho" + "me/sample",
        "192." + "168.21.34",
        "fd12:" + "3456::1",
        '"tick' + 'ets": [1234]',
        "50-cloud" + "bsd-nvidia.conf",
        "Sample checks the pic" + "ture",
    )
    for number, sample in enumerate(samples, 1):
        if not matches(sample):
            raise ValueError(f"pattern control {number} did not match")
    internal_samples = {
        "bare issue": "(#" + "2345)",
        "labeled issue": "ti" + "cket: 2345",
        "mixed case": "tRa" + "Ck No. 2345",
        "number with a colon": "ti" + "cket number: 2345",
        "number with an equals sign": "is" + "sue number = 2345",
        "shell continuation": "# Tr" + "ack #\n# 2345",
        "patch continuation": "+ * ti" + "cket number #\n+ * # 2345",
        "named skill": "versions-as-" + "numbers",
        "skill label": "sk" + "ill example-check",
        "skill after its name": "use the example-check sk" + "ill instead",
        "memory": "mem" + "ory note",
        "review": "mer" + "ge review",
        "reviewer": "rev" + "iewer B2",
        "reviewer with a colon": "rev" + "iewer: B2",
        "review with an equals sign": "rev" + "iew=A",
        "skill with a colon": "sk" + "ill: example-check",
        "review code": "rev" + "iew A",
    }
    for label, sample in internal_samples.items():
        if not any(internal_matches(sample)):
            raise ValueError(f"pattern control {label} did not match")
    lawful_samples = (
        "#abc123 #123456 &#2345;",
        "FreeBSD PR #" + "23456 and NVIDIA bug #" + "34567",
        "discussion #" + "2345](https://github.com/org/repo/discussions/2345)",
    )
    for sample in lawful_samples:
        if any(internal_matches(sample)):
            raise ValueError("pattern control rejected an external reference or literal")
    count = len(samples) + len(internal_samples) + len(lawful_samples)
    print(f"public tree scan: {count} pattern controls passed")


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
    text = contents.decode("utf-8", errors="replace")
    offsets = [0]
    flagged = set()
    for number, line in enumerate(text.splitlines(keepends=True), 1):
        offsets.append(offsets[-1] + len(line))
        if matches(line.rstrip()):
            flagged.add(number)
    for hit in internal_matches(text):
        flagged.add(bisect_right(offsets, hit.start()))
    for number in sorted(flagged):
        print(f"{name}:{number}: disallowed internal reference, name, path or address ({source})")
    return len(flagged)


# Keep existing fragments, but new C and CUDA headers must use .h.
legacy_fragments = {
    "driver/core/gpu-access/nvga_format.inc",
    "driver/core/gpu-access/nvga_init.inc",
    "driver/core/gpu-access/nvga_sysctl.inc",
    "driver/core/uvm-interface/nvuvm_faults.inc",
    "driver/core/uvm-interface/nvuvm_hooks.inc",
    "driver/core/uvm-interface/nvuvm_memory.inc",
    "driver/core/uvm-interface/nvuvm_peers.inc",
    "driver/core/uvm-interface/nvuvm_session.inc",
    "lib/cuda-native/libdevice/fp64/tables.inc",
    "tests/cuda-native/libdevice/cases_basic.inc",
    "tests/cuda-native/libdevice/cases_convert.inc",
    "tests/cuda-native/libdevice/cases_edges.inc",
    "tests/cuda-native/libdevice/cases_erf.inc",
    "tests/cuda-native/libdevice/cases_fast.inc",
    "tests/cuda-native/libdevice/cases_fp32.inc",
    "tests/cuda-native/libdevice/cases_fp64_explog.inc",
    "tests/cuda-native/libdevice/cases_fp64_hyper.inc",
    "tests/cuda-native/libdevice/cases_fp64_trig.inc",
    "tests/cuda-native/libdevice/cases_int.inc",
    "tests/cuda-native/libdevice/cases_special.inc",
}


def scan():
    root = Path(os.fsdecode(subprocess.check_output(
        ["git", "rev-parse", "--show-toplevel"]).rstrip(b"\n")))
    failures = 0
    for name, indexed in indexed_files(root):
        if name.endswith(".inc") and name not in legacy_fragments:
            print(f"{name}: new .inc fragment, use a header")
            failures += 1
        if matches(name) or any(internal_matches(name)):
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
