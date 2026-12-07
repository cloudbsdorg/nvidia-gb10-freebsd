#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# seat_display_write_test.sh - Track #2375: six NVKMS commands change what
# the screen shows and must need the seat grant.
#
# /dev/nvidia-modeset is 0660 root:video, so any user of the video group may
# open it and send every command of the modeset core.  Fifteen commands are
# gated by the core's own permission model, which needs modeset ownership and
# so the seat grant; six had no check at all (SET_CURSOR_IMAGE, MOVE_CURSOR,
# SET_DPY_ATTRIBUTE, SET_LAYER_POSITION, ENABLE_VBLANK_SYNC_OBJECT and
# VRR_SIGNAL_SEMAPHORE).  They now ask the OS layer first.
#
#   (a) the predicate nvkms_cbsd_display_write_allowed() is cut out of the
#       patched nvidia-modeset-freebsd.c and compiled in userland against
#       fakes of the kernel (tests/data/nvidia_display_write_harness.c, with
#       the real seat glue): no grant -> refused; granted uid, granted gid,
#       root, kernel client -> allowed; a jailed caller -> refused; and it
#       answers as the grab hook does;
#   (b) the patches of patches/ogkm/ are applied to a copy of the MIT core,
#       and each of the six handlers is pinned: it asks first (no call
#       before the check), it refuses with FALSE (EPERM to the caller), and
#       nothing else in the core asks;
#   (c) man/nvidia.4 names the six commands and what refuses them;
#   (d) every pin and every part of the predicate is run against planted
#       defects (the check deleted from one handler, a check that lets the
#       caller through, a predicate that forgets the jail, ...): each must
#       turn this test red, so a check that cannot fail is caught.
#
# The real-host run (the six commands from a video-group user with no grant,
# then from the granted user) is tests/seat-display-write-host/run.sh; the
# test-boot kit runs it, this test does not load a module.
#
# Run: sh tests/seat_display_write_test.sh

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
. "$REPO/scripts/lib.sh"
. "$TESTSDIR/pins_lib.sh"
WORK=${GB10_WORK:-$REPO/work}
ver=$(sources_get "$REPO/SOURCES" ogkm_tag) || { echo "FAIL: no ogkm_tag in SOURCES"; exit 1; }
OGKMSRC=$WORK/sources/open-gpu-kernel-modules-$ver
TARBALLSRC=$WORK/sources/NVIDIA-FreeBSD-x86_64-580.178.04/src/nvidia-modeset
FAKE=$TESTSDIR/seat_policy
HARNESS=$TESTSDIR/data/nvidia_display_write_harness.c
GLUEDIR=$REPO/driver/core/seat

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/seat-display-write.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

# The six commands, as handler:COMMAND pairs: the handler of the core that
# runs the command, and the enum name the manual page and the probe use.
PAIRS="SetCursorImage:SET_CURSOR_IMAGE MoveCursor:MOVE_CURSOR
SetDpyAttribute:SET_DPY_ATTRIBUTE SetLayerPosition:SET_LAYER_POSITION
EnableVblankSyncObject:ENABLE_VBLANK_SYNC_OBJECT
VrrSignalSemaphore:VRR_SIGNAL_SEMAPHORE"
HANDLERS=$(printf '%s\n' $PAIRS | sed 's/:.*//' | tr '\n' ' ')
COMMANDS=$(printf '%s\n' $PAIRS | sed 's/.*://' | tr '\n' ' ')
HOOK=nvkms_cbsd_display_write_allowed
# The argument every call passes: a kernel client is always allowed.
HOOKARGRE='pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE'

DISPLAY_WRITE_PATCH=$REPO/patches/ogkm/seat/02-display-write.diff

[ -f "$OGKMSRC/src/nvidia-modeset/src/nvkms.c" ] || { echo "FAIL: missing the open modeset core under $OGKMSRC (set GB10_WORK)"; exit 1; }
[ -f "$TARBALLSRC/nvidia-modeset-freebsd.c" ] || { echo "FAIL: missing the driver sources under $TARBALLSRC (set GB10_WORK)"; exit 1; }

# stage <dir>: the OS layer and the core with the patches applied.  Every
# patch of patches/ogkm/ that changes nvkms.c is applied in the order the
# build applies them (the series); the display write patch must be one of them.
stage() {
	_d=$1
	rm -rf "$_d"
	mkdir -p "$_d/os/nvidia-modeset" "$_d/core/src/nvidia-modeset/src"
	cp "$TARBALLSRC/nvidia-modeset-freebsd.c" "$_d/os/nvidia-modeset/nvidia-modeset-freebsd.c"
	. "$REPO/tests/patch_lib.sh"
	cp "$TARBALLSRC/nvidia-modeset-os-interface.h" "$_d/os/nvidia-modeset/nvidia-modeset-os-interface.h"
	PATCH_FUZZ=0 apply_sections \
	    "$REPO/patches/freebsd/display/02-modeset-os-layer.diff" "$_d/os" \
	    nvidia-modeset/nvidia-modeset-freebsd.c nvidia-modeset/nvidia-modeset-os-interface.h ||
	    { echo "FAIL the OS layer patch does not apply"; exit 1; }
	[ -f "$DISPLAY_WRITE_PATCH" ] ||
	    { echo "FAIL the patch $DISPLAY_WRITE_PATCH is missing"; exit 1; }
	cp "$OGKMSRC/src/nvidia-modeset/src/nvkms.c" "$_d/core/src/nvidia-modeset/src/nvkms.c"
	for _e in $(series_list "$REPO/patches/ogkm"); do
		_p=$REPO/patches/ogkm/$_e
		grep -q '^+++ src/nvidia-modeset/src/nvkms\.c' "$_p" || continue
		PATCH_FUZZ=0 apply_sections "$_p" "$_d/core" src/nvidia-modeset/src/nvkms.c ||
		    { echo "FAIL the patch $_p does not apply"; exit 1; }
	done
}

# ---------------------------------------------------------------------
# (a) the predicate
# ---------------------------------------------------------------------

# extract_hooks <os file> <out>: from the constant of the refusal log to the
# end of the DRM seat hook (the last of the three).  That span holds the log statics, the
# credential helper and the grab hook, which the hooks use.  The constant
# comes first in the patch; a patch that moves it makes the hook unfindable
# and the test says so.
extract_hooks() {
	awk '
	/^#define NV_SEAT_REFUSAL_LOGS_PER_SECOND/ { on = 1 }
	on { print }
	on && /^nvkms_cbsd_seat_allowed\(/ { seen = 1 }
	on && seen && /^}/ { exit }
	' "$1" > "$2"
	grep -q "^$HOOK(" "$2"
}

# run_predicate <os file> <out>: 0 green, 1 red, 2 no build or no hook
run_predicate() {
	rm -rf "$T/h"
	mkdir -p "$T/h"
	extract_hooks "$1" "$T/h/modeset_hooks.inc" || return 2
	awk '/^enum NvKmsCbsdSeatOp \{/,/^\};/' "$OSH" > "$T/h/seat_ops.inc"
	grep -q NV_SEAT_OP_COUNT "$T/h/seat_ops.inc" || return 2
	cp "$GLUEDIR/nv_seat_glue.h" "$GLUEDIR/nv_seat_policy.h" "$T/h/"
	if ! cc -std=gnu11 -O1 -Wall -Wextra -Wno-unused-function \
	    -Wno-unused-parameter -Werror \
	    -I "$T/h" -I "$FAKE" -o "$T/h/h" "$HARNESS" >"$2" 2>&1; then
		return 2
	fi
	(ulimit -c 0; "$T/h/h") >>"$2" 2>&1 || return 1
	return 0
}

stage "$T/stage"
OS=$T/stage/os/nvidia-modeset/nvidia-modeset-freebsd.c
OSH=$T/stage/os/nvidia-modeset/nvidia-modeset-os-interface.h
CORE=$T/stage/core/src/nvidia-modeset/src/nvkms.c

run_predicate "$OS" "$T/real.out" && r=0 || r=$?
case $r in
0)	ok "the display write predicate passes every scenario ($(tail -1 "$T/real.out"))" ;;
1)	cat "$T/real.out"; bad "the display write predicate fails a scenario" ;;
*)	head -5 "$T/real.out"; bad "the OS layer has no $HOOK or the harness does not build" ;;
esac

# omutant <name> <perl on the OS layer>: the predicate test must go red
omutant() {
	perl -0pe "$2" "$OS" > "$T/os.mut"
	if cmp -s "$OS" "$T/os.mut"; then
		bad "the predicate mutant $1 changed nothing"
		return
	fi
	run_predicate "$T/os.mut" "$T/mut.out" && r=0 || r=$?
	case $r in
	1)	ok "the predicate mutant $1 is red" ;;
	2)	bad "the predicate mutant $1 did not build: $(head -3 "$T/mut.out" | tr '\n' ' ')" ;;
	*)	bad "the predicate mutant $1 stays green" ;;
	esac
}

# Everything below changes the one decision (nv_seat_decide, which the grab,
# display write and DRM hooks share): the match is limited to its text.
HOOKBODY='(nv_seat_decide\(enum NvKmsCbsdSeatOp op, NvBool isKernelClient\)\n\{(?:(?!\n\}).)*)'
omutant "the hook lets everybody through" \
    "s/$HOOKBODY/my \$b = \$1; \$b =~ s{return NV_FALSE;}{return NV_TRUE;}g; \$b/se"
omutant "the hook does not ask the seat policy" \
    "s/$HOOKBODY/my \$b = \$1; \$b =~ s{if \\(nv_seat_grab_allowed\\([^)]*\\)\\)}{if (1)}; \$b/se"
omutant "the hook does not pass the uid to the policy" \
    "s/$HOOKBODY/my \$b = \$1; \$b =~ s{nv_seat_grab_allowed\\(([^,]*), uid, gid\\)}{nv_seat_grab_allowed(\$1, 0, gid)}; \$b/se"
omutant "the hook does not pass the gid to the policy" \
    "s/$HOOKBODY/my \$b = \$1; \$b =~ s{nv_seat_grab_allowed\\(([^,]*), uid, gid\\)}{nv_seat_grab_allowed(\$1, uid, 0)}; \$b/se"
omutant "the hook forgets a kernel client" \
    's/(nv_seat_caller\(NvBool isKernelClient[^)]*\)\n\{(?:(?!\n\}).)*?)if \(!isKernelClient\)/$1if (1)/s'
omutant "a root inside a jail is the seat daemon" \
    's/uid = jailed\(cred\) \? NV_SEAT_UID_NONE :/uid = 0 ? NV_SEAT_UID_NONE :/'
omutant "the gid of the caller is not read" \
    's/gid = \(unsigned int\)cred->cr_gid;/gid = 0;/'
omutant "a caller with no credential is let through" \
    's/if \(cred == NULL\) \{\n(\s*)return NV_FALSE;/if (cred == NULL) {\n$1return NV_TRUE;/'
omutant "the refusal log is not rate limited" \
    "s/$HOOKBODY/my \$b = \$1; \$b =~ s{if \\(ppsratecheck\\([^)]*\\)\\)}{if (1)}; \$b/se"
omutant "the refusal is not logged" \
    "s/$HOOKBODY/my \$b = \$1; \$b =~ s{if \\(ppsratecheck\\(}{if (0 && ppsratecheck(}; \$b/se"

# the DRM seat hook and the operation table
omutant "the DRM hook drops the operation bound" \
    's/if \(op >= NV_SEAT_OP_COUNT\) \{\n\s*return NV_FALSE;\n\s*\}\n//'
omutant "the DRM hook passes isKernelClient TRUE" \
    's/nv_seat_decide\(\(enum NvKmsCbsdSeatOp\)op, NV_FALSE\)/nv_seat_decide((enum NvKmsCbsdSeatOp)op, NV_TRUE)/'
omutant "the word table is short by one" \
    's/    \[NV_SEAT_OP_DRM_SCANOUT_READ\] = "scanout read",\n//'
omutant "two words of the table are swapped" \
    's/\[NV_SEAT_OP_DRM_DELEGATE\] = "delegation"/[NV_SEAT_OP_DRM_DELEGATE] = "grab"/'
omutant "every DRM operation logs without the DRM suffix" \
    's/op >= NV_SEAT_OP_FIRST_DRM \? " through DRM" : ""/""/'
omutant "the operations share one log bucket" \
    's/nv_seat_log_last\[op\], &nv_seat_log_pps\[op\]/nv_seat_log_last[0], \&nv_seat_log_pps[0]/'
omutant "the DRM hook refuses nobody who has a grant" \
    's/(nvkms_cbsd_seat_allowed\(NvU32 op\)\n\{(?:(?!\n\}).)*)return nv_seat_decide\(\(enum NvKmsCbsdSeatOp\)op, NV_FALSE\);/$1return NV_FALSE;/s'

# ---------------------------------------------------------------------
# (b) the six handlers of the core
# ---------------------------------------------------------------------

# handler_text <core file> <name>: the function, comments stripped
handler_text() {
	pin_strip "$1" | awk -v n="$2" '
	$0 ~ "^static NvBool " n "\\(" { on = 1 }
	on { print }
	on && /^}/ { exit }'
}

# handler_problems <core file> <name>: what is wrong with the check of one
# handler; nothing printed means the handler asks first and refuses.
handler_problems() {
	_t=$(handler_text "$1" "$2")
	if [ -z "$_t" ]; then
		echo "the handler $2 is not in the core"
		return
	fi
	# the body: everything after the line that is exactly "{"
	_body=$(printf '%s\n' "$_t" | awk 'b { print } /^\{$/ { b = 1 }')
	_at=$(printf '%s\n' "$_body" | grep -n "$HOOK(" | head -1 | cut -d: -f1)
	if [ -z "$_at" ]; then
		echo "$2 does not ask whether the caller may change the display"
		return
	fi
	if [ "$(printf '%s\n' "$_body" | grep -c "$HOOK(")" -ne 1 ]; then
		echo "$2 asks more than once"
	fi
	# nothing but declarations before the check: no lookup, no allocation,
	# no hardware access
	_before=$(printf '%s\n' "$_body" | head -n $((_at - 1)))
	if printf '%s\n' "$_before" | grep -q '('; then
		echo "$2 calls something before it asks whether the caller may change the display"
	fi
	# the whole statement of the check: from the call to the brace that
	# closes the if
	_ask=$(printf '%s\n' "$_body" | awk -v at="$_at" 'NR >= at { print } NR >= at && /^    }$/ { exit }')
	if ! printf '%s\n' "$_ask" | tr '\n' ' ' | grep -Eq "$HOOK\( *$HOOKARGRE *\)"; then
		echo "$2 does not tell the OS layer whether the caller is a kernel client"
	fi
	if ! printf '%s\n' "$_ask" | grep -q 'if (!'"$HOOK"; then
		echo "$2 does not refuse when the OS layer says no"
	fi
	if ! printf '%s\n' "$_ask" | grep -q 'return FALSE;'; then
		echo "$2 does not return FALSE (EPERM) to a caller that may not change the display"
	fi
}

core_problems() {	# core_problems <core file> <OS layer file>
	for _h in $HANDLERS; do
		handler_problems "$1" "$_h"
	done
	# the handlers that ask are exactly the six: a seventh command that
	# needs the grant is added to HANDLERS on purpose, with its audit line
	_asking=$(pin_strip "$1" | awk -v hook="$HOOK(" '
	    /^[A-Za-z_][A-Za-z0-9_ *]*[ *][A-Za-z0-9_]+\(/ {
		split($0, a, "(")
		n = split(a[1], w, /[ *]+/)
		fn = w[n]
	    }
	    /^}/ { fn = "" }
	    index($0, hook) { print (fn == "" ? "(outside a function)" : fn) }' | sort | tr '\n' ' ')
	_want=$(printf '%s\n' $HANDLERS | sort | tr '\n' ' ')
	if [ "$_asking" != "$_want" ]; then
		echo "the handlers that ask are: $_asking, the six are: $_want"
	fi
	# a refusal reaches the caller as EPERM and the handler's answer is the
	# dispatcher's answer
	_disp=$(pin_strip "$1" | awk '/^NvBool nvKmsIoctl\(/ { on = 1 } on { print } on && /^}/ { exit }')
	pin_has "$_disp" 'ret = dispatch\[cmd\]\.proc\(pOpen, pParamsKernelPointer\);' ||
	    echo "the dispatcher does not take the handler's answer"
	pin_has "$_disp" '^    return ret;$' ||
	    echo "the dispatcher does not return the handler's answer"
	_ioc=$(pin_strip "$2" | awk '/^static int nvkms_ioctl_common$/ { on = 1 } on { print } on && /^}/ { exit }')
	pin_has "$_ioc" 'return ret \? 0 : EPERM;' ||
	    echo "the OS layer does not turn a refusal into EPERM"
}

out=$(core_problems "$CORE" "$OS")
if [ -z "$out" ]; then
	ok "the six handlers ask whether the caller may change the display, first, and refuse"
else
	echo "$out"
	bad "the handlers do not all ask first"
fi

# cmutant <name> <perl on the core>: the pins must go red
cmutant() {
	perl -0pe "$2" "$CORE" > "$T/core.mut"
	if cmp -s "$CORE" "$T/core.mut"; then
		bad "the core mutant $1 changed nothing"
		return
	fi
	if [ -z "$(core_problems "$T/core.mut" "$OS")" ]; then
		bad "the core mutant $1 is not caught"
	else
		ok "the core mutant $1 is caught"
	fi
}

# cgreen <name> <perl on the core>: a harmless rewrite; the pins must stay green
cgreen() {
	perl -0pe "$2" "$CORE" > "$T/core.mut"
	if cmp -s "$CORE" "$T/core.mut"; then
		bad "the core rewrite $1 changed nothing"
		return
	fi
	if [ -z "$(core_problems "$T/core.mut" "$OS")" ]; then
		ok "the core rewrite $1 keeps the pins green"
	else
		bad "the core rewrite $1 turns the pins red"
	fi
}

perl -0pe 's/return ret \? 0 : EPERM;/return 0;/' "$OS" > "$T/os.eperm"
if cmp -s "$OS" "$T/os.eperm"; then
	bad "the OS mutant without EPERM changed nothing"
elif [ -z "$(core_problems "$CORE" "$T/os.eperm")" ]; then
	bad "the OS mutant that turns a refusal into success is not caught"
else
	ok "the OS mutant that turns a refusal into success is caught"
fi

for _h in $HANDLERS; do
	# the check deleted
	cmutant "$_h loses its check" \
	    "s/(^static NvBool $_h\\((?:(?!^\\}\\n).)*?)    if \\(!$HOOK\\(\\n[^\\n]*\\n[^\\n]*\\n    \\}\\n/\$1/ms"
	# the check lets the caller through
	cmutant "$_h returns TRUE to a refused caller" \
	    "s/(^static NvBool $_h\\((?:(?!^\\}\\n).)*?if \\(!$HOOK\\(\\n[^\\n]*\\n\\s*)return FALSE;/\$1return TRUE;/ms"
	# the check moved behind the first call of the handler
	cmutant "$_h asks after the first call" \
	    "s/(^static NvBool $_h\\((?:(?!^\\}\\n).)*?)(    \\/\\*\\n     \\* CloudBSD \\(Track #2375\\)(?:(?!\\n\\n).)*\\n\\n)((?:[^\\n]+\\n)+\\n)/\$1\$3\$2/ms"
done
cmutant "the dispatcher drops the handler's answer" \
    's/ret = dispatch\[cmd\]\.proc\(pOpen, pParamsKernelPointer\);/dispatch[cmd].proc(pOpen, pParamsKernelPointer); ret = TRUE;/'
cmutant "the dispatcher returns something else" \
    's/(^NvBool nvKmsIoctl\((?:(?!^\}\n).)*?)^    return ret;$/$1    return TRUE;/ms'
cmutant "a handler tells the OS layer the caller is a kernel client" \
    's/(^static NvBool SetCursorImage\((?:(?!^\}\n).)*?nvkms_cbsd_display_write_allowed\(\n\s*)pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE/$1TRUE/ms'
cmutant "a static helper outside the six asks" \
    's/(^static NvBool GetDpyAttribute\()/static void CbsdStray(struct NvKmsPerOpen *pOpen)\n{\n    if (!nvkms_cbsd_display_write_allowed(\n            pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE)) {\n        return;\n    }\n}\n\n$1/m'
cmutant "the dispatcher asks" \
    's/(^NvBool nvKmsIoctl\((?:(?!^\}\n).)*?\n\{\n)/$1    if (!nvkms_cbsd_display_write_allowed(NV_FALSE)) {\n        return FALSE;\n    }\n/ms'
cgreen "a check is reflowed onto more lines and still asks first" \
    's/(^static NvBool MoveCursor\((?:(?!^\}\n).)*?)    if \(!nvkms_cbsd_display_write_allowed\(\n            (pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE)\)\) \{/$1    if (!nvkms_cbsd_display_write_allowed(\n            $2\n            )) {/ms'
cmutant "a handler asks the grab hook instead" \
    's/(^static NvBool SetLayerPosition\((?:(?!^\}\n).)*?)nvkms_cbsd_display_write_allowed\(/$1nvkms_cbsd_modeset_grab_allowed(/ms'
cmutant "a seventh handler asks" \
    's/(^static NvBool GetDpyAttribute\((?:(?!^\}\n).)*?\n\{\n(?:[^\n(]*\n)*?)/$1    if (!nvkms_cbsd_display_write_allowed(pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE)) {\n        return FALSE;\n    }\n/ms'

# ---------------------------------------------------------------------
# (c) the manual page
# ---------------------------------------------------------------------

# man_block <man page>: the subsection that lists the commands, up to the
# next section heading.
man_block() {
	awk '/^\.Ss "?Display write commands"?$/ { on = 1; next }
	    on && /^\.S[sh] / { exit }
	    on { print }' "$1"
}

man_problems() {	# man_problems <man page>
	_b=$(man_block "$1")
	if [ -z "$_b" ]; then
		echo "$1 has no subsection \"Display write commands\""
		return
	fi
	for _c in $COMMANDS; do
		if ! printf '%s\n' "$_b" | grep -q -e "NVKMS_IOCTL_$_c"; then
			echo "$1 does not name the command $_c in that subsection"
		fi
	done
	for _w in 'display write' 'EPERM' 'seat grant'; do
		if ! printf '%s\n' "$_b" | grep -q -e "$_w"; then
			echo "that subsection of $1 does not say \"$_w\""
		fi
	done
}

out=$(man_problems "$REPO/man/nvidia.4")
if [ -z "$out" ]; then
	ok "man/nvidia.4 names the six commands and the grant they need"
else
	echo "$out"
	bad "man/nvidia.4 does not document the display write check"
fi
for _c in $COMMANDS; do
	sed "s/NVKMS_IOCTL_$_c/NVKMS_IOCTL_X/g" "$REPO/man/nvidia.4" > "$T/man.mut"
	if [ -z "$(man_problems "$T/man.mut")" ]; then
		bad "the man mutant without $_c is not caught"
	else
		ok "the man mutant without $_c is caught"
	fi
done
for _w in 'display write' 'EPERM' 'seat grant'; do
	sed "s/$_w/X/g" "$REPO/man/nvidia.4" > "$T/man.mut"
	if [ -z "$(man_problems "$T/man.mut")" ]; then
		bad "the man mutant without \"$_w\" is not caught"
	else
		ok "the man mutant without \"$_w\" is caught"
	fi
done
if ! command -v mandoc >/dev/null 2>&1; then
	bad "mandoc is not installed: the manual page cannot be linted (pkg install mandoc)"
else
	if mandoc -T lint -W warning "$REPO/man/nvidia.4" >"$T/lint.out" 2>&1 && [ ! -s "$T/lint.out" ]; then
		ok "man/nvidia.4 is mandoc -T lint -W warning clean"
	else
		head -5 "$T/lint.out"
		bad "man/nvidia.4 is not mandoc -T lint clean"
	fi
fi

# ---------------------------------------------------------------------
# (e) the kit of the real-host run
# ---------------------------------------------------------------------

HOST=$REPO/tests/seat-display-write-host
if [ -f "$HOST/run.sh" ] && [ -f "$HOST/display_write_probe.c" ]; then
	if sh -n "$HOST/run.sh"; then
		ok "the real-host run script is valid sh"
	else
		bad "the real-host run script is not valid sh"
	fi
	# the probe builds against the patched headers with every warning an error
	mkdir -p "$T/hostinc"
	cp "$TARBALLSRC/nvkms-ioctl.h" "$T/hostinc/nvkms-ioctl.h"
	. "$REPO/tests/patch_lib.sh"
	patch_section "$REPO/patches/freebsd/display/02-modeset-os-layer.diff" \
	    nvidia-modeset/nvkms-ioctl.h | patch -d "$T/hostinc" -s ||
	    bad "the seat ioctl header patch does not apply"
	if cc -Wall -Wextra -Werror -I "$T/hostinc" \
	    -I "$OGKMSRC/src/nvidia-modeset/interface" \
	    -I "$OGKMSRC/src/common/sdk/nvidia/inc" \
	    -I "$OGKMSRC/src/common/unix/common/inc" \
	    -I "$OGKMSRC/src/common/inc" \
	    -I "$OGKMSRC/src/common/unix/common/utils/interface" \
	    -o "$T/probe" "$HOST/display_write_probe.c" >"$T/probe.out" 2>&1; then
		ok "the probe builds against the patched headers"
		"$T/probe" bogus >/dev/null 2>&1
		[ $? -eq 2 ] && ok "the probe refuses an unknown command (exit 2)" ||
		    bad "the probe does not refuse an unknown command"
		"$T/probe" -n "$T/no-such-node" move-cursor >/dev/null 2>&1
		[ $? -eq 3 ] && ok "the probe reports a missing node (exit 3)" ||
		    bad "the probe does not report a missing node"
		"$T/probe" -n /dev/null grant >/dev/null 2>&1
		[ $? -eq 2 ] && ok "the probe refuses a grant without a user (exit 2)" ||
		    bad "the probe does not refuse a grant without a user"
		# the probe sends every one of the six commands, by the name
		# of the core's own enum
		for _c in $COMMANDS; do
			grep -q "NVKMS_IOCTL_$_c," "$HOST/display_write_probe.c" ||
			    bad "the probe does not send $_c"
		done
	else
		head -5 "$T/probe.out"
		bad "the probe does not build"
	fi
	sh "$HOST/run.sh" >/dev/null 2>&1
	[ $? -eq 2 ] && ok "the run script refuses to run without a user (exit 2)" ||
	    bad "the run script does not refuse to run without a user"
	# the run script names each of the six commands and revokes on exit
	for _c in set-cursor-image move-cursor set-dpy-attribute set-layer-position \
	    enable-vblank-sync-object vrr-signal-semaphore; do
		grep -q -- "$_c" "$HOST/run.sh" || bad "the run script does not drive $_c"
	done
	grep -q 'trap cleanup EXIT' "$HOST/run.sh" && grep -q 'probe" revoke' "$HOST/run.sh" ||
	    bad "the run script does not revoke the grant on every way out"
else
	bad "the real-host kit tests/seat-display-write-host/ is missing"
fi

if [ "$failed" -ne 0 ]; then
	echo "seat_display_write_test.sh: FAIL ($failed failures, $passed ok)"
	exit 1
fi
echo "seat_display_write_test.sh: PASS ($passed checks)"
