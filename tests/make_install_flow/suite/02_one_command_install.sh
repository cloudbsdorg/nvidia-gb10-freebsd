#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 2 of 18: one command install
# Sourced by make_install_flow_test.sh; not a program of its own.
#


# (a) exact one-command install, with command-line licence acceptance.
run_install "$W1" "$D1" "$S/installed.out" ACCEPT_NVIDIA_LICENSE=1
rc=$?
# GB10_FLOW_SAMPLES_ONLY=1 (tests/readme_install_doc_test.sh): write the output
# of the planted blocked run, the planted install and the doas next steps into
# GB10_FLOW_SAMPLES, and exit non-zero unless all three behaved.
if [ "${GB10_FLOW_SAMPLES_ONLY:-0}" = 1 ]; then
	_so=1
	if [ -d "${GB10_FLOW_SAMPLES:-}" ] && [ "$rc_blocked_sample" = 1 ] && [ "$rc" = 0 ] \
	    && env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=doas MK_DESTDIR= sh "$repo/scripts/make.sh" _next-steps 2>/dev/null > "$S/next-doas.out" \
	    && env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=doas MK_DESTDIR= sh "$repo/scripts/make.sh" _next-note 2>/dev/null > "$S/next-note.out" \
	    && grep -q 'kldload nvidia-drm' "$S/next-doas.out" && [ -s "$S/next-note.out" ]; then
		cp "$S/blocked.out" "$S/installed.out" "$S/next-doas.out" "$S/next-note.out" "$GB10_FLOW_SAMPLES/" && _so=0
	fi
	exit "$_so"
fi
if [ "$rc" = 0 ] && grep -q '/boot/modules/nvidia.ko' "$S/installed.out" \
    && grep -q 'staged under' "$S/installed.out" \
    && ! grep -q '^next: ' "$S/installed.out" \
    && [ -f "$D1/boot/modules/nvidia.ko" ] \
    && grep -q 'accepted by ACCEPT_NVIDIA_LICENSE=1' "$W1/sources/nvidia-licence.accepted"; then
	ok "one command installs and says where the files are staged"
else
	bad "installed English (rc $rc): $(tail -n 5 "$S/installed.out" | tr '\n' ' ')"
fi

D1J=$S/d1-json
new_dest "$D1J"
run_install "$W1" "$D1J" "$S/installed.json" ACCEPT_NVIDIA_LICENSE=1 JSON=1
rc=$?
if [ "$rc" = 0 ] && python3 -I - "$S/installed.json" "$S/installed.out" <<'EOF'
import json, re, sys
raw = open(sys.argv[1]).read()
d = json.loads(raw)
assert raw.count('\n{') == 0
assert d["schema_version"] == "2.1" and d["tool"] == "install"
assert d["schema_version_major"] == 2 and d["schema_version_minor"] == 1
assert d["outcome"] == "installed" and d["blockers"] == []
assert d["kind"] == "summary", d
assert "resume" not in d, d.get("resume")
paths = [x["path"] for x in d["installed"]]
assert "/boot/modules/nvidia.ko" in paths
assert len(paths) == len(set(paths)) and paths
assert all(set(x) == {"path", "mode"} for x in d["installed"])
english = []
for line in open(sys.argv[2]):
    m = re.match(r"installed (\S+) (\S+)\s*$", line)
    if m:
        english.append({"path": m.group(1), "mode": m.group(2)})
assert english == d["installed"], (english, d["installed"])
# A staged install has no next step: the files are only staged, so there is
# nothing to run on this system.  The explanation is prose, in the note.
assert d["next"] == [], d["next"]
assert d["requires_root_shell"] == [], d["requires_root_shell"]
assert "staged under" in d["note"] and "nothing was loaded" in d["note"], d["note"]
EOF
then ok "installed JSON is one object and agrees with English"; else bad "installed JSON (rc $rc): $(tail -n 4 "$S/installed.json" | tr '\n' ' ')"; fi
