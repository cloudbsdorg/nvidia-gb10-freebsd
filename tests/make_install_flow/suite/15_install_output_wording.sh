#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 15 of 18: install output wording
# Sourced by make_install_flow_test.sh; not a program of its own.
#

# ---- install output wording: the notes, the commands, the licence fix ------

# The summary is called here with a stubbed root method, so the live system is
# never touched: a live install would load a module.  The functions come from
# make.sh by name; a missing one fails loudly below.
fn_extract "$repo/scripts/make/install.sh" install_summary install_next_list install_next_steps \
    install_next_note install_next_root_note install_next_staged_note install_next_notes \
    install_root_method install_nvrm_command install_schema_fields root_cmd su_quote \
    install_next_add install_next_render install_next_parse install_resume_command \
    >> "$S/hook-fns.sh"
for _fn in install_summary install_next_list install_next_steps install_next_note \
    install_next_root_note install_next_staged_note install_next_notes \
    install_root_method install_nvrm_command install_schema_fields root_cmd su_quote \
    install_next_add install_next_render install_next_parse install_resume_command; do
	( . "$S/hook-fns.sh"; command -v "$_fn" > /dev/null ) \
	    || bad "the function $_fn is missing from the make steps"
done
# summary ROOT-METHOD JSON [DESTDIR] [PREFIX]: the summary of an installed
# live install, with ROOT-METHOD as the way this user becomes root.
summary() {
	(
		. "$S/hook-fns.sh"
		_rmstub=$1
		root_method() { printf '%s\n' "$_rmstub"; }
		DESTDIR=${3:-}
		PREFIX=${4:-/usr/local}
		# the version the driver emits, read from the driver itself
		install_schema_version=$(sed -n 's/^install_schema_version=//p' "$repo/scripts/make/install.sh")
		install_records='/boot/modules/nvidia.ko|555
'
		install_blockers=
		MK_JSON=$2
		install_summary installed
	)
}
_sum_none=$(summary none 0)
_sum_doas=$(summary doas 0)
_sum_json_none=$(summary none 1)
_sum_json_doas=$(summary doas 1)
printf '%s\n' "$_sum_json_doas" > "$S/sum.json"
# The fixture is the output of the generator: the same live summary, with a
# doas user, has the same next steps, the same note and the same root steps.
if python3 -I - "$repo" "$S/sum.json" <<'PEOF'
import json, os, sys
repo = sys.argv[1]
fixture = json.load(open(os.path.join(repo, "tests/fixtures/make-install.json")))
live = json.load(open(sys.argv[2]))
assert fixture["next"] == live["next"], (fixture["next"], live["next"])
assert fixture["note"] == live["note"], (fixture["note"], live["note"])
assert fixture["requires_root_shell"] == live["requires_root_shell"], fixture["requires_root_shell"]
assert fixture["schema_version"] == live["schema_version"], fixture["schema_version"]
PEOF
then ok "the fixture is what the generator emits for a doas user"
else bad "the fixture and the generated summary differ"; fi
# The root note stands before the list of commands; the boot-load note after
# it; every next: line is a command and nothing else.
printf '%s\n' "$_sum_none" > "$S/sum.none"
cat > "$S/sum.none.want" <<'XEOF'
installed /boot/modules/nvidia.ko 555
the firmware setting and the module load run as root (this user has no doas, sudo or su): ask an administrator to run them as root, or open a root shell on the console and run them there.
next: kenv hw.nvidia.registry.EnableGpuFirmware=1
next: kldload nvidia-drm
next: kldstat
next: nvrm-info --json
To load the driver at boot instead of the firmware setting and the module load, run make configure YES=1 once.
install: installed
XEOF
if cmp -s "$S/sum.none" "$S/sum.none.want"; then
	ok "with no root tool the commands are bare and the root note says what to do"
else
	bad "the summary with no root tool: $(printf '%s' "$_sum_none" | tr '\n' '|')"
fi
if ! printf '%s\n' "$_sum_doas" | grep -q 'no doas, sudo or su' \
    && printf '%s\n' "$_sum_doas" | grep -q 'make configure YES=1'; then
	ok "with a root tool there is no root note, and the boot-load note comes after the list"
else
	bad "the summary with doas: $(printf '%s' "$_sum_doas" | tr '\n' '|')"
fi
# The JSON: the next array holds commands only, the steps that need a root
# shell are named by index, and the notes are prose in their own field.
if printf '%s\n' "$_sum_json_none" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
assert d["next"] == ["kenv hw.nvidia.registry.EnableGpuFirmware=1", "kldload nvidia-drm",
                     "kldstat", "nvrm-info --json"], d["next"]
assert all(" as root" not in n for n in d["next"]), d["next"]
assert d["requires_root_shell"] == [0, 1], d["requires_root_shell"]
assert "no doas, sudo or su" in d["note"], d["note"]
assert "open a root shell" in d["note"], d["note"]
assert "make configure YES=1" in d["note"], d["note"]
' && printf '%s\n' "$_sum_json_doas" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
assert d["next"] == ["doas kenv hw.nvidia.registry.EnableGpuFirmware=1", "doas kldload nvidia-drm",
                     "kldstat", "nvrm-info --json"], d["next"]
assert d["requires_root_shell"] == [], d["requires_root_shell"]
assert "no doas" not in d["note"], d["note"]
assert d["note"].startswith("To load the driver at boot"), d["note"]
'; then
	ok "the JSON next array holds commands only and the notes are their own field"
else
	bad "the JSON summary: $(printf '%s\n' "$_sum_json_none" | tr '\n' ' ')"
fi
# One notion of "no root tool": a root method that is empty or unknown means
# the same thing as none, and then the commands are bare and the note says
# they run as root.
for _rm in '' unknown none; do
	_sum_rm=$(summary "$_rm" 0)
	_sum_json_rm=$(summary "$_rm" 1)
	if printf '%s\n' "$_sum_rm" | grep -q '^next: kenv hw.nvidia.registry.EnableGpuFirmware=1$' \
	    && printf '%s\n' "$_sum_rm" | grep -q 'no doas, sudo or su' \
	    && printf '%s\n' "$_sum_json_rm" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
assert d["next"][0] == "kenv hw.nvidia.registry.EnableGpuFirmware=1", d["next"]
assert d["requires_root_shell"] == [0, 1], d["requires_root_shell"]
assert "no doas, sudo or su" in d["note"], d["note"]
'; then
		ok "the root method [$_rm] means no root tool: bare commands and the root note"
	else
		bad "the root method [$_rm]: $(printf '%s\n' "$_sum_rm" | tr '\n' '|')"
	fi
done
# A staged install has no next step at all: the files are only staged, so
# there is nothing to run on this system, and the explanation is the note.
_sum_staged=$(summary none 0 /some/stage)
_sum_json_staged=$(summary none 1 /some/stage)
if ! printf '%s\n' "$_sum_staged" | grep -q '^next: ' \
    && printf '%s\n' "$_sum_staged" | grep -q 'staged under /some/stage' \
    && printf '%s\n' "$_sum_json_staged" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
assert d["next"] == [], d["next"]
assert d["requires_root_shell"] == [], d["requires_root_shell"]
assert "staged under /some/stage" in d["note"], d["note"]
assert "nothing was loaded" in d["note"], d["note"]
'; then
	ok "a staged install has no next step, and its note says where the files are"
else
	bad "the staged summary: $(printf '%s\n' "$_sum_staged" | tr '\n' '|')"
fi
# A PREFIX the user chose: the tool is not on PATH, so the command names the
# installed path.
_sum_json_prefix=$(summary doas 1 '' /opt/gb10)
if printf '%s\n' "$_sum_json_prefix" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
assert d["next"][-1] == chr(39) + "/opt/gb10/sbin/nvrm-info" + chr(39) + " --json", d["next"]
'; then
	ok "with a PREFIX the check command names the installed tool"
else
	bad "the summary with a PREFIX: $(printf '%s\n' "$_sum_json_prefix" | tr '\n' ' ')"
fi
# The note and the steps come from one list: the note names the steps it
# replaces instead of counting them.
if grep -q 'install_next_load=' "$repo/scripts/make/install.sh" \
    && ! grep -q 'the first two next steps' "$repo/scripts/make/install.sh"; then
	ok "the boot-load note names the steps it replaces, it does not count them"
else
	bad "the boot-load note still counts the steps"
fi
# su root -c: the command is quoted, so a single quote in it cannot break out.
_suq=$(. "$S/hook-fns.sh"; su_quote "echo it's here")
_suw=$(eval "printf '%s' $_suq" 2>/dev/null)
_suc=$(. "$S/hook-fns.sh"; root_method() { printf 'su\n'; }; root_cmd su "echo it's here")
if [ "$_suw" = "echo it's here" ] \
    && [ "$_suc" = "su root -c 'echo it'\''s here'" ]; then
	ok "the su command is quoted, so a single quote in it cannot break out"
else
	bad "the su quoting: [$_suc] (word: [$_suw])"
fi
# The licence fix names the terminal way of accepting it, and a terminal run
# of make install really asks the licence question.
if grep -q 'on a terminal and answer the licence question' "$S/blocked.out" \
    && grep -q 'Do you accept the NVIDIA driver licence' "$S/lic.out"; then
	ok "the licence fix names the terminal way, and make install asks on a terminal"
else
	bad "the licence fix does not name a way that works: $(grep '^fix:' "$S/blocked.out" | tr '\n' ' ')"
fi

