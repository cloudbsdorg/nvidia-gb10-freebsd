#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 6 of 18: licence fix
# Sourced by make_install_flow_test.sh; not a program of its own.
#

# The licence fix is written once: the fix of a licence that was never
# accepted and the fix of a licence that changed since it was accepted are the
# same command.  The behaviour, not the source text, is what is checked.
WCH=$S/wchanged
DCH=$S/dchanged
plant_work "$WCH"
new_dest "$DCH"
run_install "$WCH" "$DCH" "$S/changed-accepted.out" ACCEPT_NVIDIA_LICENSE=1
rc=$?
# A new tarball with a different licence text: the acceptance on record is
# for the old one, so the licence must be accepted again.
printf 'NVIDIA Driver License Agreement (test copy, changed)\n' > "$WCH/sources/$top/doc/license.txt"
tar -cJf "$WCH/sources/$top.tar.xz" -C "$WCH/sources" "$top"
snap "$DCH" > "$S/changed.before"
run_install "$WCH" "$DCH" "$S/changed.out"
rc=$?
snap "$DCH" > "$S/changed.after"
_changed_fix=$(sed -n 's/^fix: //p' "$S/changed.out" | head -n 1)
_changed_reason=$(sed -n 's/^blocked licence: //p' "$S/changed.out" | head -n 1)
if [ "$rc" = 1 ] && [ -n "$_changed_fix" ] \
    && [ -f "$WCH/sources/nvidia-licence.accepted" ] \
    && [ "$_changed_fix" = "make install DESTDIR='$DCH' ACCEPT_NVIDIA_LICENSE=1" ] \
    && [ "$_changed_fix" = "$(sed -n 's/^fix: //p' "$S/blocked.out" | head -n 1 | sed "s|$D1|$DCH|")" ] \
    && printf '%s\n' "$_changed_fix" | sh -n 2>/dev/null \
    && printf '%s\n' "$_changed_reason" | grep -q 'changed since it was accepted'; then
	ok "a changed licence gets the same fix as an unaccepted one, and it is a command"
else
	bad "the changed-licence fix (rc $rc): [$_changed_fix] reason: [$_changed_reason]"
fi
# The acceptance must match the licence that blocked.  The settings file
# (the acceptance on record) names an old licence text: it is not an
# acceptance of the licence now required, so the install stays blocked and
# writes nothing.  The message names the licence now required, and the one
# the record names.
_new_lic=$(sha256 -q "$WCH/sources/$top/doc/license.txt")
_old_lic=$(sed -n 1p "$WCH/sources/nvidia-licence.accepted" 2>/dev/null)
if [ "$_new_lic" != "$_old_lic" ] \
    && printf '%s\n' "$_changed_reason" | grep -qF "the licence now required is NVIDIA driver licence sha256:$_new_lic" \
    && printf '%s\n' "$_changed_reason" | grep -qF "the acceptance on record is for sha256:$_old_lic" \
    && cmp -s "$S/changed.before" "$S/changed.after"; then
	ok "a settings file accepting an old licence text: the install stays blocked and the message names the licence required"
else
	bad "the licence the message names: [$_changed_reason] (required: $_new_lic, on record: $_old_lic)"
fi
# The machine output names the same licences as the English one.
run_blocked_driver_json "$WCH" "$DCH" "$S/changed.json"
rc=$?
if [ "$rc" = 1 ] && python3 -I - "$S/changed.json" "$_new_lic" "$_old_lic" <<'PEOF'
import json, sys
d = json.load(open(sys.argv[1]))
new, old = sys.argv[2], sys.argv[3]
assert d["outcome"] == "blocked", d["outcome"]
b = [x for x in d["blockers"] if x["name"] == "licence"]
assert len(b) == 1, d["blockers"]
assert "the licence now required is NVIDIA driver licence sha256:" + new in b[0]["reason"], b[0]["reason"]
assert "the acceptance on record is for sha256:" + old in b[0]["reason"], b[0]["reason"]
PEOF
then ok "the machine output names the licence required and the one the record names"
else bad "the licence in the machine output: $(head -c 300 "$S/changed.json")"; fi
# The fix accepts exactly the licence the blocker named: the acceptance it
# records is the one for the licence now required, never the one the old
# record carried over.
DCH2=$S/dchanged2
new_dest "$DCH2"
run_install "$WCH" "$DCH2" "$S/changed-fixed.out" ACCEPT_NVIDIA_LICENSE=1
rc=$?
_rec_now=$(sed -n 1p "$WCH/sources/nvidia-licence.accepted" 2>/dev/null)
_rec_id=$(sed -n 3p "$WCH/sources/nvidia-licence.accepted" 2>/dev/null)
if [ "$rc" = 0 ] && [ "$_rec_now" = "$_new_lic" ] \
    && [ "$_rec_id" = "NVIDIA driver licence sha256:$_new_lic" ]; then
	ok "the fix accepts exactly the licence the blocker named, and the record names it"
else
	bad "the acceptance the fix records: [$_rec_now] [$_rec_id] (the licence required: $_new_lic)"
fi
