#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Check that each pending native API and PTX row has one device probe."""
import json
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[3]
inventory = root / "docs/coverage/native-cuda.jsonl"
areas = {"driver_api", "runtime_api", "cublas", "cublas_types", "ptx"}
with inventory.open() as source:
    expected = {
        row["id"] for row in map(json.loads, source)
        if row.get("area") in areas and row.get("status") == "implemented-untested"
    }
manifest = Path(__file__).with_name("device-cuda-rows.txt")
entries = {}
for line in manifest.read_text().splitlines():
    row_id, program, *args = line.split()
    if row_id in entries or len(args) > 1:
        sys.exit(f"duplicate or malformed coverage entry {line}")
    entries[row_id] = program
if expected != entries.keys():
    sys.exit(f"missing {expected - entries.keys()}, unexpected {entries.keys() - expected}")
for script in ("make-be.sh", "check-be.sh"):
    lines = (manifest.parent.parent / script).read_text().splitlines()
    allowed = next(line for line in lines if line.startswith("OPTIONAL=")).split('"')[1].split()
    unknown = set(entries.values()).difference(allowed)
    if unknown:
        sys.exit(f"{script} does not stage or verify {sorted(unknown)}")
print(f"{len(entries)} coverage IDs, {len(set(entries.values()))} device programs")
