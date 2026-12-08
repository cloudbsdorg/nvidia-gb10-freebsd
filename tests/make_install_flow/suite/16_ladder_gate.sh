#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 16 of 18: ladder gate
# Sourced by make_install_flow_test.sh; not a program of its own.
#

# ---- the ladder gate: every next step is one pasteable command -------------

# A PREFIX is a path the user typed.  Every command that names it quotes the
# path as one word, so a prefix with a space in it names the tool that was
# installed and not the first word of the path.
PFXDIR="$S/prefix with space"
mkdir -p "$PFXDIR/sbin"
printf '#!/bin/sh\nprintf "FAKE-NVRM\\n"\n' > "$PFXDIR/sbin/nvrm-info"
chmod 755 "$PFXDIR/sbin/nvrm-info"
_next=$(env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=doas MK_DESTDIR= MK_PREFIX="$PFXDIR" \
    sh "$repo/scripts/make.sh" _next-steps 2>/dev/null)
_next_last=$(printf '%s\n' "$_next" | tail -n 1)
_next_run=$(cd "$S" && sh -c "$_next_last" 2>/dev/null)
if [ "$_next_run" = "FAKE-NVRM" ]; then
	ok "a PREFIX with a space names one executable: the command runs the installed tool"
else
	bad "the command for a PREFIX with a space: [$_next_last] (it ran: [$_next_run])"
fi
# A PREFIX with a shell metacharacter in it cannot run another command: the
# path is quoted, so the semicolon is part of the name and not a command
# separator.
INJ=$S/injection
mkdir -p "$INJ"
SENT=$INJ/sentinel
_inj=$(env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=doas MK_DESTDIR= \
    MK_PREFIX="$INJ/pfx;touch $SENT #" \
    sh "$repo/scripts/make.sh" _next-steps 2>/dev/null)
_inj_last=$(printf '%s\n' "$_inj" | tail -n 1)
(cd "$INJ" && sh -c "$_inj_last" >/dev/null 2>&1)
if [ ! -e "$SENT" ]; then
	ok "a PREFIX with a shell metacharacter cannot run another command"
else
	bad "the command for a PREFIX with a metacharacter ran it: [$_inj_last]"
fi
# A PREFIX with a command substitution in it is data: the substitution is
# never run, and the rendered command holds it as text.
SENT2=$INJ/sentinel-substitution
_sub=$(env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=doas MK_DESTDIR= \
    MK_PREFIX="$INJ/pfx\$(touch $SENT2)" \
    sh "$repo/scripts/make.sh" _next-steps 2>/dev/null)
if [ ! -e "$SENT2" ] && printf '%s\n' "$_sub" | grep -qF '$(touch '; then
	ok "a PREFIX with a command substitution in it is data: it is not run"
else
	bad "a PREFIX with a command substitution ran it: [$_sub]"
fi
# The same with a backtick: the record holds it as text as well.
SENT3=$INJ/sentinel-backtick
_sub2=$(env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=doas MK_DESTDIR= \
    MK_PREFIX="$INJ/pfx\`touch $SENT3\`" \
    sh "$repo/scripts/make.sh" _next-steps 2>/dev/null)
if [ ! -e "$SENT3" ] && printf '%s\n' "$_sub2" | grep -qF '`touch '; then
	ok "a PREFIX with a backtick in it is data: it is not run"
else
	bad "a PREFIX with a backtick ran it: [$_sub2]"
fi
# A record never carries a raw dollar sign or a raw backtick: every one of
# them is escaped, so no shell that reads a record can expand what the
# user typed, and the bytes round-trip.
_rec_in='a$(touch x)b`touch y`c'
_rec_enc=$(. "$S/hook-fns.sh"; blk_esc "$_rec_in")
_rec_rt=$(. "$S/hook-fns.sh"; blk_unesc "$_rec_enc")
_rec_raw=$(printf '%s' "$_rec_enc" | LC_ALL=C awk '{
	n = length($0)
	for (i = 1; i <= n; i++) {
		c = substr($0, i, 1)
		if ((c == "$" || c == "`") && (i == 1 || substr($0, i - 1, 1) != "\\")) bad = 1
	}
} END { print bad + 0 }')
if [ "$_rec_raw" = 0 ] && [ "$_rec_rt" = "$_rec_in" ]; then
	ok "a record escapes every dollar sign and backtick, and gives the bytes back"
else
	bad "a record carries a raw dollar sign or backtick: [$_rec_enc]"
fi
# A PREFIX with a newline in it is refused: the next steps travel one
# command per line, and a newline in a path would make two of them.
_nl=$(env GB10_TEST_HOOKS=1 MK_DESTDIR= MK_PREFIX="$INJ/pfx
second" sh "$repo/scripts/make.sh" _next-steps 2>&1)
_rc=$?
if [ "$_rc" != 0 ] && printf '%s\n' "$_nl" | grep -qi 'newline'; then
	ok "a PREFIX with a newline is refused before any command is built from it"
else
	bad "a PREFIX with a newline (rc $_rc): $(printf '%s\n' "$_nl" | tr '\n' ' ')"
fi

# The licence alternatives keep the settings that change where the install
# goes: following one must not turn a staged install into a live one.
_reason=$(sed -n 's/^blocked licence: //p' "$S/blocked.out" | head -n 1)
if printf '%s\n' "$_reason" | grep -q "make install DESTDIR='$D1' ACCEPT_ALL_LICENSES=1" \
    && printf '%s\n' "$_reason" | grep -q "run make install DESTDIR='$D1' on a terminal" \
    && ! printf '%s\n' "$_reason" | grep -q 'run make install on a terminal'; then
	ok "the licence alternatives keep the DESTDIR the install was given"
else
	bad "the licence alternatives: [$_reason]"
fi
# The same with a PREFIX the user chose: that one is kept too.
_reason_pfx=$(sed -n 's/^blocked licence: //p' "$S/blocked-prefix.out" | head -n 1)
if printf '%s\n' "$_reason_pfx" | grep -q "PREFIX='/opt/gb10'" \
    && printf '%s\n' "$_reason_pfx" | grep -q "run make install DESTDIR='$DPFX' PREFIX='/opt/gb10' on a terminal"; then
	ok "the licence alternatives keep the PREFIX the install was given"
else
	bad "the licence alternatives with a PREFIX: [$_reason_pfx]"
fi

# The steps that need a root shell are named by requires_root_shell: the
# field says what it means, and it is empty when the commands carry the
# root tool.
_sum_root_none=$(summary none 1)
_sum_root_doas=$(summary doas 1)
if printf '%s\n' "$_sum_root_none" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
assert "requires_root_shell" in d, sorted(d)
assert "requires_root" not in d, sorted(d)
assert d["requires_root_shell"] == [0, 1], d["requires_root_shell"]
assert d["next"][0].endswith("kenv hw.nvidia.registry.EnableGpuFirmware=1"), d["next"]
assert d["next"][1].endswith("kldload nvidia-drm"), d["next"]
' && printf '%s\n' "$_sum_root_doas" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
assert d["requires_root_shell"] == [], d["requires_root_shell"]
'; then
	ok "requires_root_shell names the steps that need a root shell"
else
	bad "requires_root_shell: $(printf '%s\n' "$_sum_root_none" | tr -d '\n' | head -c 200)"
fi
# The indexes come from the records the commands come from: a copy of the
# generator with one step before the privileged ones moves them.
cp "$repo/scripts/make/install.sh" "$S/make-extra-step.sh"
sed "s|^\tinstall_next_add 'the firmware setting'|\tinstall_next_add 'a first check' 'true' '' ''\n&|" \
    "$S/make-extra-step.sh" > "$S/make-extra-step.patched.sh"
fn_extract "$S/make-extra-step.patched.sh" install_next_list install_next_add install_next_render install_next_parse \
    >> "$S/hook-fns.sh"
_extra=$( . "$S/hook-fns.sh"; root_method() { printf 'none\n'; }; DESTDIR=; PREFIX=/usr/local; \
    install_next_list installed; printf '%s' "$install_next_root" )
_cmds=$( . "$S/hook-fns.sh"; root_method() { printf 'none\n'; }; DESTDIR=; PREFIX=/usr/local; \
    install_next_list installed; printf '%s' "$install_next_cmds" )
_load=$( . "$S/hook-fns.sh"; root_method() { printf 'none\n'; }; DESTDIR=; PREFIX=/usr/local; \
    install_next_list installed; printf '%s' "$install_next_load" )
if [ "$_extra" = "1
2" ] && [ "$(printf '%s\n' "$_cmds" | head -n 1)" = "true" ] \
    && [ "$_load" = "the firmware setting and the module load" ]; then
	ok "the root-shell indexes follow the records: a step before them moves them"
else
	bad "the root-shell indexes do not follow the records: [$_extra] (first step: [$(printf '%s\n' "$_cmds" | head -n 1)])"
fi
# The note names a way to become root that a user without a root tool can
# actually take.
if printf '%s\n' "$_sum_none" | grep -qi 'administrator' \
    && printf '%s\n' "$_sum_none" | grep -qi 'console'; then
	ok "the no-root-tool note names an escalation route"
else
	bad "the no-root-tool note names no way to become root: $(printf '%s\n' "$_sum_none" | head -n 2 | tr '\n' ' ')"
fi

# A blocked install has no next steps: the module was never installed, so
# kldload cannot work, and nothing was staged.  The licence is not accepted,
# so the install blocks before it copies anything.
BND=$S/wblocked
DND=$S/dblocked
plant_work "$BND"
new_dest "$DND"
run_install "$BND" "$DND" "$S/blocked-destdir.out"
rc=$?
if [ "$rc" = 1 ] && grep -q '^install: blocked' "$S/blocked-destdir.out" \
    && ! grep -q '^next: ' "$S/blocked-destdir.out" \
    && ! grep -q 'staged under' "$S/blocked-destdir.out" \
    && ! grep -q 'make configure YES=1' "$S/blocked-destdir.out" \
    && ! grep -q 'run as root' "$S/blocked-destdir.out"; then
	ok "a blocked staged install names no next step"
else
	bad "a blocked staged install names next steps (rc $rc): $(grep -E '^(next:|To load|the files)' "$S/blocked-destdir.out" | tr '\n' ' ')"
fi
# The same without a DESTDIR: the install is blocked before any root step.
(cd "$repo" && env -u ACCEPT_NVIDIA_LICENSE -u ACCEPT_ALL_LICENSES -u ACCEPT_EULA \
    GB10_TEST_HOOKS=1 FETCH=/bin/false SHA256="$H/sha256" GIT="$H/git" \
    MK_WORK="$BND" MK_DESTDIR= MK_SYSDIR="$BND/src/sys" MK_BSDSRCTOP="$BND/src" \
    MK_DRMKMODDIR="$BND-drm" sh scripts/make.sh install) > "$S/blocked-live.out" 2>&1 < /dev/null
rc=$?
if [ "$rc" = 1 ] && grep -q '^install: blocked' "$S/blocked-live.out" \
    && ! grep -q '^next: ' "$S/blocked-live.out" \
    && ! grep -q 'staged under' "$S/blocked-live.out" \
    && ! grep -q 'make configure YES=1' "$S/blocked-live.out" \
    && ! grep -q 'run as root' "$S/blocked-live.out"; then
	ok "a blocked live install names no next step"
else
	bad "a blocked live install names next steps (rc $rc): $(grep -E '^(next:|To load|the files)' "$S/blocked-live.out" | tr '\n' ' ')"
fi
# The machine output agrees: no next steps and no note for a blocked install.
(cd "$repo" && env -u ACCEPT_NVIDIA_LICENSE -u ACCEPT_ALL_LICENSES -u ACCEPT_EULA \
    GB10_TEST_HOOKS=1 FETCH=/bin/false SHA256="$H/sha256" GIT="$H/git" \
    MK_WORK="$BND" MK_DESTDIR= MK_SYSDIR="$BND/src/sys" MK_BSDSRCTOP="$BND/src" \
    MK_DRMKMODDIR="$BND-drm" MK_JSON=1 sh scripts/make.sh install) > "$S/blocked-live.json" 2>/dev/null < /dev/null
if python3 -I - "$S/blocked-live.json" <<'PEOF'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["outcome"] != "installed", d["outcome"]
assert d["next"] == [], d["next"]
assert "note" not in d, d.get("note")
PEOF
then ok "a blocked install has no next steps and no note in the machine output"
else bad "the blocked summary: $(head -c 200 "$S/blocked-live.json")"; fi

