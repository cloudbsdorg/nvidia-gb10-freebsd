#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 5 of 18: preflight
# Sourced by make_install_flow_test.sh; not a program of its own.
#

# make preflight (the install-prereqs view) keeps naming install-prereqs.
WPF=$S/wpf
plant_work "$WPF"
_wp=$(cd "$repo" && env -u ACCEPT_NVIDIA_LICENSE -u ACCEPT_ALL_LICENSES GB10_TEST_HOOKS=1 \
    MK_WORK="$WPF" MK_SYSDIR="$WPF/src/sys" MK_BSDSRCTOP="$WPF/src" MK_DRMKMODDIR="$WPF-drm" \
    sh scripts/make.sh preflight --json 2>/dev/null < /dev/null)
if printf '%s\n' "$_wp" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
r = [x for x in d["status"] if x["name"] == "licence"]
assert len(r) == 1 and r[0]["fix"] == sys.argv[1], r' "$LICFIX_PRE"; then
	ok "make preflight: the licence fix names make install-prereqs"
else
	bad "preflight licence fix: $(printf '%s' "$_wp" | grep -o '"fix": "make install-prereqs[^"]*"' | head -n 2 | tr '\n' ' ')"
fi
# The warning path: the acceptance setting is set, so the licence is a
# warning, not a blocker.  Its fix must still carry the acceptance setting,
# or a user who copies it into a shell without it does not accept anything.
WWA=$S/wwarn
DWA=$S/dwarn
plant_work "$WWA"
new_dest "$DWA"
_wpwarn=$(cd "$repo" && env -u ACCEPT_NVIDIA_LICENSE -u ACCEPT_ALL_LICENSES GB10_TEST_HOOKS=1 \
    MK_ACCEPT_NVIDIA_LICENSE=1 MK_WORK="$WWA" MK_DESTDIR="$DWA" \
    MK_SYSDIR="$WWA/src/sys" MK_BSDSRCTOP="$WWA/src" MK_DRMKMODDIR="$WWA-drm" \
    sh scripts/make.sh preflight --json 2>/dev/null < /dev/null)
if printf '%s\n' "$_wpwarn" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
r = [x for x in d["status"] if x["name"] == "licence"]
assert len(r) == 1, r
assert r[0]["state"] == "warn", r
fix = r[0]["fix"]
assert "ACCEPT_NVIDIA_LICENSE=1" in fix, fix
assert "DESTDIR=" in fix, fix
'; then
	ok "the licence warning keeps the acceptance setting in its fix"
else
	bad "licence warning fix: $(printf '%s' "$_wpwarn" | grep -o '"name": "licence"[^}]*' | head -n 1)"
fi
