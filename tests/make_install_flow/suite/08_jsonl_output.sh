#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 8 of 18: jsonl output
# Sourced by make_install_flow_test.sh; not a program of its own.
#


# JSONL carries progress objects followed by exactly the same summary shape.
D1L=$S/d1-jsonl
new_dest "$D1L"
run_install "$W1" "$D1L" "$S/installed.jsonl" ACCEPT_NVIDIA_LICENSE=1 JSONL=1
rc=$?
if [ "$rc" = 0 ] && python3 -I - "$S/installed.jsonl" <<'EOF'
import json, sys
rows = [json.loads(line) for line in open(sys.argv[1]) if line.strip()]
assert len(rows) > 1
assert all(r.get("tool") == "install" for r in rows)
assert all(r.get("kind") == "progress" for r in rows[:-1])
assert rows[-1]["outcome"] == "installed" and rows[-1]["blockers"] == []
# The summary row carries the discriminator the contract promises, so a
# consumer that dispatches on kind finds every record it gets.
assert rows[-1]["kind"] == "summary", rows[-1]
assert any(r["path"] == "/boot/modules/nvidia.ko" for r in rows[-1]["installed"])
# The version of the contract is the schema's version, in the summary and in
# every progress record, with its parts as integers.
for r in rows:
    assert r["schema_version"] == "2.1", r
    assert r["schema_version_major"] == 2 and r["schema_version_minor"] == 1, r
# The phase of a progress record is a machine value: it never changes, so a
# consumer that filters on phase == "install" keeps seeing the copy phase.
# Only the English line uses the clearer word.
phases = [r["phase"] for r in rows[:-1]]
assert phases, rows
assert set(phases) <= {"prereqs", "build", "stage", "install"}, phases
assert "install" in phases, phases
EOF
then ok "JSONL emits progress records then the install summary"; else bad "installed JSONL (rc $rc): $(tail -n 4 "$S/installed.jsonl" | tr '\n' ' ')"; fi
