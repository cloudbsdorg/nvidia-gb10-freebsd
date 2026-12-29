#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Check that each GB10 test boot 8 coverage row records its device probe."""
import json
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[3]
inventory = root / "docs/coverage/native-cuda.jsonl"
areas = {"driver_api", "runtime_api", "cublas", "cublas_types", "ptx"}
run = "GB10 test boot 8 (2026-12-20, BE nvidia-native-tools-test-20261220-9)"
kit_row = "device-cuda-rows"
expected_count = 143
evidence_prefix = f"{run}, kit row {kit_row}: "
with inventory.open() as source:
    proven = {
        row["id"]: row for row in map(json.loads, source)
        if row.get("record") == "item" and row["area"] in areas
        and (row.get("evidence") or "").startswith(evidence_prefix)
    }

manifest = Path(__file__).with_name(f"{kit_row}.txt")
entries = {}
for line in manifest.read_text().splitlines():
    fields = line.split()
    if not fields:
        sys.exit("empty coverage entry")
    row_id, *invocation = fields
    if row_id in entries or not 1 <= len(invocation) <= 2:
        sys.exit(f"duplicate or malformed coverage entry {line}")
    entries[row_id] = invocation

if len(entries) != expected_count:
    sys.exit(f"expected {expected_count} coverage entries, found {len(entries)}")
if proven.keys() != entries.keys():
    missing = sorted(proven.keys() - entries.keys())
    unexpected = sorted(entries.keys() - proven.keys())
    sys.exit(f"missing {missing}, unexpected {unexpected}")
for row_id, invocation in entries.items():
    row = proven[row_id]
    if row["status"] != "covered-tested":
        sys.exit(f"{row_id}: expected covered-tested, found {row['status']}")
    output = "-".join(invocation) + ".out"
    evidence = f"{evidence_prefix}{' '.join(invocation)} passed ({output})."
    if row["evidence"] != evidence:
        sys.exit(f"{row_id}: expected device evidence {evidence}")

programs = {invocation[0] for invocation in entries.values()}
for script in ("make-be.sh", "check-be.sh"):
    lines = (manifest.parent.parent / script).read_text().splitlines()
    allowed = next(line for line in lines if line.startswith("OPTIONAL=")).split('"')[1].split()
    unknown = programs.difference(allowed)
    if unknown:
        sys.exit(f"{script} does not stage or verify {sorted(unknown)}")
print(f"{len(entries)} coverage IDs, {len(programs)} device programs")
