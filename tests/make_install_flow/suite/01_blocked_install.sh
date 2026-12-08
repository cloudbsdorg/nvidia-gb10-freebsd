#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 1 of 18: blocked install
# Sourced by make_install_flow_test.sh; not a program of its own.
#


W1=$S/w1
D1=$S/d1
plant_work "$W1"
new_dest "$D1"
snap "$D1" > "$S/blocked.before"

# (b) no accepted licence, no accept setting and no terminal: blocked before
# even a manifest or a destination directory can be written.
run_install "$W1" "$D1" "$S/blocked.out"
rc=$?
rc_blocked_sample=$rc
snap "$D1" > "$S/blocked.after"
if [ "$rc" = 1 ] && grep -q 'ACCEPT_NVIDIA_LICENSE=1' "$S/blocked.out" \
    && cmp -s "$S/blocked.before" "$S/blocked.after" \
    && [ ! -e "$D1/var/db/nvidia-gb10-freebsd/installed.manifest" ] \
    && [ ! -e "$W1/sources/nvidia-licence.accepted" ]; then
	ok "an unaccepted licence blocks with its fix and no destination change"
else
	bad "licence block (rc $rc): $(tail -n 3 "$S/blocked.out" | tr '\n' ' ')"
fi

run_install "$W1" "$D1" "$S/blocked.make.json" JSON=1
make_rc=$?
snap "$D1" > "$S/blocked-make-json.after"
run_blocked_driver_json "$W1" "$D1" "$S/blocked.json"
driver_rc=$?
snap "$D1" > "$S/blocked-driver-json.after"
if [ "$make_rc" = 1 ] && [ "$driver_rc" = 1 ] \
    && cmp -s "$S/blocked.before" "$S/blocked-make-json.after" \
    && cmp -s "$S/blocked.before" "$S/blocked-driver-json.after" \
    && python3 -I - "$S/blocked.json" "$S/blocked.out" "$S/blocked.make.json" <<'EOF'
import json, sys
raw = open(sys.argv[1]).read()
d = json.loads(raw)
assert raw.count('\n{') == 0
assert d["schema_version"] == "2.1" and d["tool"] == "install"
assert d["schema_version_major"] == 2 and d["schema_version_minor"] == 1
assert d["outcome"] == "blocked" and d["installed"] == []
assert d["kind"] == "summary", d
assert "resume" not in d, d.get("resume")
b = [b for b in d["blockers"] if b["name"] == "licence"]
assert len(b) == 1 and "ACCEPT_NVIDIA_LICENSE=1" in b[0]["fix"]
assert [x["index"] for x in d["blockers"]] == list(range(len(d["blockers"])))
assert b[0]["reason"] in open(sys.argv[2]).read() and b[0]["fix"] in open(sys.argv[2]).read()
# Root make passes every setting through unchanged.  On BSD make its own
# diagnostics follow this object on stdout; on GNU make stdout ends here.
assert open(sys.argv[3]).read().startswith(raw)
EOF
then ok "blocked driver JSON is clean and root make emits the same blocker"; else bad "blocked JSON (make rc $make_rc, driver rc $driver_rc): $(tail -n 3 "$S/blocked.json" | tr '\n' ' ')"; fi

# ACCEPT_EULA is deliberately not an alias and cannot accept anything.
W3=$S/w3
D3=$S/d3
plant_work "$W3"
new_dest "$D3"
snap "$D3" > "$S/eula.before"
run_install "$W3" "$D3" "$S/eula.out" ACCEPT_EULA=1
rc=$?
snap "$D3" > "$S/eula.after"
if [ "$rc" = 1 ] && cmp -s "$S/eula.before" "$S/eula.after" \
    && [ ! -e "$W3/sources/nvidia-licence.accepted" ]; then
	ok "ACCEPT_EULA=1 does not accept the NVIDIA licence"
else
	bad "ACCEPT_EULA alias (rc $rc)"
fi
