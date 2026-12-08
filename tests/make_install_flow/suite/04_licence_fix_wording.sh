#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 4 of 18: licence fix wording
# Sourced by make_install_flow_test.sh; not a program of its own.
#


# Output wording (Track #2440): the fix names the command the user ran and the
# settings that change where the install goes, the progress lines carry a
# phase word, and the next steps are commands to paste.
# The blocked run above went to a DESTDIR, so the fix keeps it.
LICFIX_RUN="make install DESTDIR='$D1' ACCEPT_NVIDIA_LICENSE=1"
LICFIX_PRE='make install-prereqs ACCEPT_NVIDIA_LICENSE=1'
if grep -qxF "fix: $LICFIX_RUN" "$S/blocked.out" \
    && ! grep -q 'make install-prereqs' "$S/blocked.out" \
    && python3 -I - "$S/blocked.json" "$LICFIX_RUN" <<'PEOF'
import json, sys
d = json.load(open(sys.argv[1]))
b = [x for x in d["blockers"] if x["name"] == "licence"]
assert len(b) == 1, b
assert b[0]["fix"] == sys.argv[2], b[0]["fix"]
PEOF
then ok "make install: the blocked licence fix names make install and the DESTDIR, in English and JSON"
else bad "licence fix names the wrong command: $(grep '^fix:' "$S/blocked.out" | tr '\n' ' ')"; fi
# The fix is a command: it is valid shell and it says what to do.
if printf '%s\n' "$LICFIX_RUN" | sh -n 2>/dev/null \
    && grep -q 'accept every licence instead run make install' "$S/blocked.out"; then
	ok "the licence fix is one pasteable command, and the other ways are prose"
else
	bad "the licence fix is not a command: $(grep '^fix:' "$S/blocked.out" | tr '\n' ' ')"
fi
# The same fix with a PREFIX the user chose: the fix keeps that too.  The work
# tree is fresh, so the licence is not accepted yet and the run blocks.
WPFX=$S/wpfix
DPFX=$S/dpfix
plant_work "$WPFX"
new_dest "$DPFX"
run_install "$WPFX" "$DPFX" "$S/blocked-prefix.out" PREFIX=/opt/gb10
rc=$?
LICFIX_PREFIX="make install DESTDIR='$DPFX' PREFIX='/opt/gb10' ACCEPT_NVIDIA_LICENSE=1"
if [ "$rc" = 1 ] && grep -qxF "fix: $LICFIX_PREFIX" "$S/blocked-prefix.out"; then
	ok "the licence fix keeps the PREFIX the user gave"
else
	bad "licence fix with a PREFIX (rc $rc): $(grep '^fix:' "$S/blocked-prefix.out" | tr '\n' ' ')"
fi
