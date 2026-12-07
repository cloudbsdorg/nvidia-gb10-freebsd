#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# seat_alloc_device_test.sh - Track #2375: the address of the VT framebuffer
# stays out of user space.
#
# NVKMS_IOCTL_ALLOC_DEVICE replies with vtFbBaseAddress and vtFbSize, the
# physical address and size of the firmware console framebuffer.  Only a
# kernel-space client gets them: the KAPI devices of nvidia-drm and of the
# console owner.  A user-space client (the seat owner, a granted session,
# root or a stranger of the video group) receives zeros, because the reply
# block of a user client is zeroed by the core and the two assignments sit
# inside the kernel-client condition.  The open core already has the
# condition; this test pins it so that a core bump or a patch cannot lose it:
#
#   (a) in the patched core every write to reply.vtFbBaseAddress and
#       reply.vtFbSize sits inside the block of
#       if (pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE), the two
#       assignments are the only plain writes in src/nvidia-modeset/src/*.c
#       (after the patches of nvkms.c), and no else branch assigns them;
#   (b) the reply block of a user-space client is zeroed: nvKmsIoctl() copies
#       a user client's parameters into a zeroed allocation and copies in
#       the request part only;
#   (c) man/nvidia.4 says that a user-space client receives zeros;
#   (d) planted defects, each of which must turn the pins red: the condition
#       deleted (the assignments run for everybody), the condition widened to
#       any client, an assignment outside the condition, an else branch that
#       assigns, a second writer elsewhere in the core, the allocation made
#       without zeroing, the whole parameter block copied in, the man page
#       sentence dropped.
#
# Run: sh tests/seat_alloc_device_test.sh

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

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/seat-alloc-device.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

COND='if (pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE) {'
SRCDIR=src/nvidia-modeset/src

[ -f "$OGKMSRC/$SRCDIR/nvkms.c" ] || { echo "FAIL: missing the open modeset core under $OGKMSRC (set GB10_WORK)"; exit 1; }

# stage <dir>: the sources of the core's src/ directory with every patch of
# patches/ogkm/ that changes nvkms.c applied, in the order the build applies
# them.
stage() {
	rm -rf "$1"
	mkdir -p "$1/core/$SRCDIR"
	cp "$OGKMSRC/$SRCDIR"/*.c "$1/core/$SRCDIR/"
	for _p in "$REPO"/patches/ogkm/patch-*src_nvidia-modeset_src_nvkms.c; do
		[ -f "$_p" ] || { echo "FAIL no nvkms.c patch found under patches/ogkm"; exit 1; }
		patch -d "$1/core" -p0 -E -s -F0 -i "$_p" ||
		    { echo "FAIL the patch $_p does not apply"; exit 1; }
	done
}

# vtfb_problems <core dir>: what is wrong with the reply of ALLOC_DEVICE
vtfb_problems() {
	_n=0
	for _f in "$1/$SRCDIR"/*.c; do
		_hits=$(pin_strip "$_f" | grep -c 'reply\.vtFb\(BaseAddress\|Size\)[[:space:]]*=[^=]')
		[ "$_hits" -eq 0 ] && continue
		if [ "${_f##*/}" != nvkms.c ]; then
			echo "${_f##*/} writes reply.vtFb* (only nvkms.c may)"
		fi
		_n=$((_n + _hits))
	done
	if [ "$_n" -ne 2 ]; then
		echo "the core has $_n writes of reply.vtFb*, the two assignments are the only ones"
	fi
	# every write sits in the block of the kernel-client condition, and the
	# block has no else branch: a stack of the open blocks
	pin_strip "$1/$SRCDIR/nvkms.c" | awk -v cond="$COND" '
	function trim(s) { sub(/^[ \t]+/, "", s); sub(/[ \t]+$/, "", s); return s }
	{
		line = trim($0)
		if (line ~ /^\}[ \t]*else/) { stack[depth] = line; next }
		if (line ~ /^\}/) { if (depth > 0) depth--; next }
		if (line ~ /reply\.vtFb(BaseAddress|Size)[ \t]*=[^=]/) {
			seen++
			if (depth == 0 || stack[depth] != cond)
				printf "the write on line %d is not inside \"%s\"\n", NR, cond
		}
		if (line ~ /\{$/) { depth++; stack[depth] = line }
	}
	END { if (seen != 2) printf "nvkms.c has %d writes of reply.vtFb*, not 2\n", seen }'
	# the user client's reply block is zeroed, and only the request is copied in
	_io=$(pin_strip "$1/$SRCDIR/nvkms.c" | awk '/^NvBool nvKmsIoctl\(/ { on = 1 } on { print } on && /^}/ { exit }')
	pin_has "$_io" 'pParamsKernelPointer = nvCalloc\(1, paramSize \+ dispatch\[cmd\]\.extraSize\);' ||
	    echo "nvKmsIoctl does not copy a user client's parameters into a zeroed allocation"
	_copyin=$(printf '%s\n' "$_io" | tr '\n' ' ' | grep -o 'nvkms_copyin([^;]*;' | head -1)
	case $_copyin in
	*'dispatch[cmd].requestOffset,'*'dispatch[cmd].requestSize);'*) ;;
	*) echo "nvKmsIoctl does not copy in the request part only" ;;
	esac
	case $_copyin in
	*paramSize*) echo "nvKmsIoctl copies in the whole parameter block, reply included" ;;
	esac
}

man_problems() {	# man_problems <man page>
	grep -q 'ALLOC_DEVICE' "$1" || { echo "$1 does not name ALLOC_DEVICE"; return; }
	grep -qi 'user-space clients, whoever they are, receive zeros' "$1" ||
	    echo "$1 does not say that user-space clients receive zeros"
}

stage "$T/stage"
CORE=$T/stage/core

out=$(vtfb_problems "$CORE")
if [ -z "$out" ]; then
	ok "the framebuffer address is written for a kernel client only, and a user reply is zeroed"
else
	echo "$out"
	bad "the framebuffer address of ALLOC_DEVICE is not kernel-only"
fi
out=$(man_problems "$REPO/man/nvidia.4")
if [ -z "$out" ]; then
	ok "man/nvidia.4 says that user-space clients receive zeros"
else
	echo "$out"
	bad "man/nvidia.4 does not document the zeros"
fi

# mutant <name> <perl on nvkms.c>: the pins must go red
mutant() {
	rm -rf "$T/m"
	cp -R "$CORE" "$T/m"
	perl -0pe "$2" "$CORE/$SRCDIR/nvkms.c" > "$T/m/$SRCDIR/nvkms.c"
	if cmp -s "$CORE/$SRCDIR/nvkms.c" "$T/m/$SRCDIR/nvkms.c"; then
		bad "the mutant $1 changed nothing"
		return
	fi
	if [ -z "$(vtfb_problems "$T/m")" ]; then
		bad "the mutant $1 is not caught"
	else
		ok "the mutant $1 is caught"
	fi
}

mutant "the condition is deleted" \
    's/    if \(pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE\) \{\n(        pParams->reply\.vtFbBaseAddress[^\n]*\n        pParams->reply\.vtFbSize[^\n]*\n)    \}\n/$1/'
mutant "the condition is widened to every client" \
    's/(    if \()pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE(\) \{\n        pParams->reply\.vtFbBaseAddress)/${1}1$2/'
mutant "the condition is the user-space client" \
    's/(    if \()pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE(\) \{\n        pParams->reply\.vtFbBaseAddress)/${1}pOpen->clientType == NVKMS_CLIENT_USER_SPACE$2/'
mutant "the size is written outside the condition" \
    's/(        pParams->reply\.vtFbSize[^\n]*\n    \}\n)/$1    pParams->reply.vtFbSize = pDevEvo->vtFbInfo.size;\n/'
mutant "an else branch assigns the address" \
    's/(        pParams->reply\.vtFbSize[^\n]*\n    \})\n/$1 else {\n        pParams->reply.vtFbBaseAddress = pDevEvo->vtFbInfo.baseAddress;\n    }\n/'
mutant "the allocation is not zeroed" \
    's/nvCalloc\(1, paramSize \+ dispatch\[cmd\]\.extraSize\)/nvAlloc(paramSize + dispatch[cmd].extraSize)/'
mutant "the whole parameter block is copied in" \
    's/(nvkms_copyin\([^;]*?)dispatch\[cmd\]\.requestSize\)/$1dispatch[cmd].paramSize)/s'

# a second writer in another file of the core
rm -rf "$T/m"
cp -R "$CORE" "$T/m"
printf '%s\n' 'static void StrayWriter(struct NvKmsAllocDeviceParams *p) { p->reply.vtFbBaseAddress = 0x1000; }' \
    >> "$T/m/$SRCDIR/nvkms-evo.c"
if [ -z "$(vtfb_problems "$T/m")" ]; then
	bad "the mutant with a second writer in nvkms-evo.c is not caught"
else
	ok "the mutant with a second writer in nvkms-evo.c is caught"
fi

sed 's/receive zeros/X/' "$REPO/man/nvidia.4" > "$T/man.mut"
if [ -z "$(man_problems "$T/man.mut")" ]; then
	bad "the man mutant without the sentence is not caught"
else
	ok "the man mutant without the sentence is caught"
fi

if [ "$failed" -ne 0 ]; then
	echo "seat_alloc_device_test.sh: FAIL ($failed failures, $passed ok)"
	exit 1
fi
echo "seat_alloc_device_test.sh: PASS ($passed checks)"
