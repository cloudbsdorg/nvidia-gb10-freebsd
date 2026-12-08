#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 10 of 18: log blockers
# Sourced by make_install_flow_test.sh; not a program of its own.
#


# ---- review round R3: log directory setup and blocker records --------------

# A log directory which cannot be created is a blocker in the normal summary.
W14=$S/w14
D14=$S/d14
plant_work "$W14"
new_dest "$D14"
mkdir -p -- "$W14/logs"
chmod 555 "$W14/logs"
run_install "$W14" "$D14" "$S/logfail.out" ACCEPT_NVIDIA_LICENSE=1
rc=$?
run_install "$W14" "$D14" "$S/logfail.json" ACCEPT_NVIDIA_LICENSE=1 JSON=1
rcj=$?
chmod 755 "$W14/logs"
if [ "$rc" = 1 ] && grep -q '^blocked logs:' "$S/logfail.out" \
    && grep -q 'fix: make .*/logs writable by you' "$S/logfail.out" \
    && grep -q '^install: blocked$' "$S/logfail.out" \
    && [ "$rcj" = 1 ] && python3 -I - "$S/logfail.json" <<'PEOF'
import json, sys
d = json.loads(open(sys.argv[1]).read().split('\n')[0])
assert d["outcome"] == "blocked", d
b = [x for x in d["blockers"] if x["name"] == "logs"]
assert b and "writable by you" in b[0]["fix"], d["blockers"]
PEOF
then ok "a log directory setup failure is a blocker in English and JSON"
else bad "log setup (rc $rc/$rcj): $(tail -n 3 "$S/logfail.out" | tr '\n' ' ') $(head -c 200 "$S/logfail.json")"; fi

# A pipe in a path must not corrupt the pipe-separated blocker record.
W15="$S/w|15"
D15=$S/d15
plant_work "$W15"
new_dest "$D15"
mkdir -p -- "$S/elsewhere15"
ln -s "$S/elsewhere15" "$W15/logs"
run_install "$W15" "$D15" "$S/pipe.out" ACCEPT_NVIDIA_LICENSE=1
rc=$?
run_install "$W15" "$D15" "$S/pipe.json" ACCEPT_NVIDIA_LICENSE=1 JSON=1
rcj=$?
if [ "$rc" = 1 ] && grep -qF "blocked logs: $W15/logs is a symbolic link" "$S/pipe.out" \
    && grep -qxF 'fix: remove the symbolic link' "$S/pipe.out" \
    && [ "$rcj" = 1 ] && python3 -I - "$S/pipe.json" "$W15" <<'PEOF'
import json, sys
d = json.loads(open(sys.argv[1]).read().split('\n')[0])
b = [x for x in d["blockers"] if x["name"] == "logs"]
assert len(b) == 1 and sys.argv[2] + "/logs is a symbolic link" in b[0]["reason"], d["blockers"]
assert b[0]["fix"] == "remove the symbolic link", b
PEOF
then ok "a pipe in a path survives the blocker record"
else bad "pipe path (rc $rc/$rcj): $(tail -n 3 "$S/pipe.out" | tr '\n' ' ')"; fi

