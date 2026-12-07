#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# drm_seat_write_test.sh - Track #2375: the DRM ioctls that change what the
# screen shows need the seat grant.
#
# nvidia-drm.ko is a kernel-space client of NVKMS, so the modeset core never
# sees the user behind a DRM ioctl and every display-changing request was
# applied with no seat check.  nv_drm_ioctl() now asks the seat first (the
# KAPI member cbsdSeatAllowed) for the commands of the table in
# src/nvidia-drm-seat/nv_drm_seat.h and returns -EPERM before drm_ioctl().
#
#   (a) the table: the real header is compiled in user space against the
#       patched KAPI header and libdrm's drm.h; every command of the list
#       below (written here from the design, not read from the header) is
#       gated as DISPLAY_WRITE, the commands that give up or only read are
#       not, a refusal needs the seat to say no, a table without the member
#       refuses, an ungated command never asks;
#   (b) the entry point: pins on the patched nvidia-drm-drv.c: the header
#       is included, the check is the first statement of nv_drm_ioctl(),
#       before drm_ioctl(), and a refusal returns -EPERM and nothing else;
#   (c) (prepare-tree_test.sh checks that prepare-tree.sh copies the header);
#   (d) every check is run against planted defects: a command dropped (one
#       run per command), the check after drm_ioctl(), EACCES instead of
#       EPERM, the check inverted (in the entry point and in the header), an
#       ungated command that asks, the member's absence let through, the
#       a match on the whole ioctl word or on the number alone, the check
#       nested in a branch.
#
# The commands waiting on the DRM master and delegation rules (SET_MASTER,
# the leases, the NVIDIA permission ioctls) and the scanout reads are not in
# this table yet.
#
# Run: sh tests/drm_seat_write_test.sh

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
. "$REPO/scripts/lib.sh"
. "$TESTSDIR/pins_lib.sh"
. "$TESTSDIR/patch_lib.sh"
WORK=${GB10_WORK:-$REPO/work}
ver=$(sources_get "$REPO/SOURCES" ogkm_tag) || { echo "FAIL: no ogkm_tag in SOURCES"; exit 1; }
PRISTINE=$WORK/sources/NVIDIA-FreeBSD-x86_64-$ver/src
LIBDRM=/usr/local/include/libdrm

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/drm-seat-write.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

# The gated commands: the display-changing rows of the design table (every
# legacy and atomic way to change the screen, the properties and the gamma).
GATED="MODE_SETCRTC MODE_SETPLANE MODE_CURSOR MODE_CURSOR2 MODE_PAGE_FLIP
MODE_ATOMIC MODE_SETPROPERTY MODE_OBJ_SETPROPERTY MODE_SETGAMMA MODE_DIRTYFB"
# Handing the display to another file: asked as a delegation.
DELEGATED="MODE_CREATE_LEASE NVIDIA_GRANT_PERMISSIONS NVIDIA_REVOKE_PERMISSIONS"
# A read of the screen: asked as a scanout read.
SCANOUT="NVIDIA_GET_CRTC_CRC32 NVIDIA_GET_CRTC_CRC32_V2"
# Never gated: giving up and reading the topology.
FREE="SET_MASTER DROP_MASTER MODE_REVOKE_LEASE MODE_RMFB GEM_CLOSE MODE_GETRESOURCES MODE_GETCRTC
MODE_GETFB MODE_GETPLANE MODE_GETCONNECTOR"
OPNAME=NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE
DELEGATE_OPNAME=NVKMS_KAPI_CBSD_SEAT_OP_DELEGATE
SCANOUT_OPNAME=NVKMS_KAPI_CBSD_SEAT_OP_SCANOUT_READ

[ -f "$PRISTINE/nvidia-drm/nvidia-drm-drv.c" ] || { echo "FAIL: missing the driver sources under $PRISTINE (set GB10_WORK)"; exit 1; }
[ -f "$LIBDRM/drm.h" ] || { echo "FAIL: $LIBDRM/drm.h is missing (pkg install libdrm)"; exit 1; }

# stage <dir>: the patched nvidia-drm-drv.c, the patched KAPI header and the
# seat header, in the layout the build uses.
stage() {
	_d=$1
	rm -rf "$_d"
	mkdir -p "$_d/tree/nvidia-drm" "$_d/tree/common/inc" "$_d/inc"
	cp "$PRISTINE/nvidia-drm/nvidia-drm-drv.c" "$_d/tree/nvidia-drm/nvidia-drm-drv.c"
	PATCH_FUZZ=0 apply_series_files "$REPO/patches/freebsd" "$_d/tree" nvidia-drm/nvidia-drm-drv.c ||
	    { echo "FAIL the patches of nvidia-drm-drv.c do not apply"; exit 1; }
	cp "$PRISTINE/common/inc/nvkms-kapi.h" "$_d/tree/common/inc/nvkms-kapi.h"
	PATCH_FUZZ=0 apply_series_files "$REPO/patches/freebsd" "$_d/tree" common/inc/nvkms-kapi.h ||
	    { echo "FAIL the KAPI header patch does not apply"; exit 1; }
	cp "$_d/tree/common/inc/nvkms-kapi.h" "$_d/inc/nvkms-kapi.h"
	mkdir -p "$_d/inc/drm"
	printf '#include <drm.h>\n' > "$_d/inc/drm/drm.h"
	cp "$REPO/src/nvidia-drm-seat/nv_drm_seat.h" "$_d/inc/nv_drm_seat.h"
}

# probe_source <out>: the user-space probe of the table
probe_source() {
	{
		cat <<'EOF'
#include <stddef.h>
#include <stdio.h>
#include <drm.h>
#include <drm_mode.h>
#include "nvkms-kapi.h"
#include "nvidia-drm-ioctl.h"
#include "nv_drm_seat.h"
#define NV_DRM_SEAT_IOCTL_NUMBER_MASK 0xffu
#define GETCONNECTOR_NUMBER 0xa7u	/* the DRM uAPI number of GETCONNECTOR */

static int asked;
static enum NvKmsKapiCbsdSeatOp asked_op;
static int answer;

static NvBool
fake_allowed(enum NvKmsKapiCbsdSeatOp op)
{
	asked++;
	asked_op = op;
	return answer;
}

static int failures;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s (%s)\n", m, #c); failures++; } } while (0)

static void
gated(unsigned int cmd, enum NvKmsKapiCbsdSeatOp want, const char *name)
{
	enum NvKmsKapiCbsdSeatOp op = NVKMS_KAPI_CBSD_SEAT_OP_COUNT;
	struct NvKmsKapiFunctionsTable kms = { .cbsdSeatAllowed = fake_allowed };

	CHECK(nv_drm_seat_gated(cmd, &op), name);
	CHECK(op == want, name);
	CHECK(nv_drm_seat_takes_display(op) == (want != SCANOUT_OP), name);
	asked = 0;
	answer = 1;
	CHECK(!nv_drm_seat_refuses(&kms, cmd), name);
	CHECK(asked == 1 && asked_op == want, name);
	answer = 0;
	CHECK(nv_drm_seat_refuses(&kms, cmd), name);
	kms.cbsdSeatAllowed = NULL;
	CHECK(nv_drm_seat_refuses(&kms, cmd), name);
	/*
	 * The core routes by group and number: the same call with another size
	 * or direction word is the same command and meets the same check, and
	 * another number or group is not this command.
	 */
	kms.cbsdSeatAllowed = fake_allowed;
	answer = 0;
	CHECK(nv_drm_seat_refuses(&kms, cmd ^ 0xffff0000u), "the size and direction bits flipped");
	CHECK(nv_drm_seat_refuses(&kms, cmd & 0x0000ffffu), "no size or direction bits");
	CHECK(nv_drm_seat_refuses(&kms, cmd | 0xe0000000u), "all direction bits");
	CHECK(!nv_drm_seat_refuses(&kms, (cmd & ~0xffu) | 0xffu), "another number of the group");
	CHECK(!nv_drm_seat_refuses(&kms, (cmd & ~0xff00u) | 0x7800u), "another group, the same number");
}

static void
free_cmd(unsigned int cmd, const char *name)
{
	enum NvKmsKapiCbsdSeatOp op;
	struct NvKmsKapiFunctionsTable kms = { .cbsdSeatAllowed = fake_allowed };

	CHECK(!nv_drm_seat_gated(cmd, &op), name);
	asked = 0;
	answer = 0;
	CHECK(!nv_drm_seat_refuses(&kms, cmd), name);
	CHECK(asked == 0, name);
	kms.cbsdSeatAllowed = NULL;
	CHECK(!nv_drm_seat_refuses(&kms, cmd), name);
}

int
main(void)
{
EOF
		for _c in $GATED; do echo "	gated(DRM_IOCTL_$_c, DISPLAY_WRITE_OP, \"$_c\");"; done
		for _c in $DELEGATED; do echo "	gated(DRM_IOCTL_$_c, DELEGATE_OP, \"$_c\");"; done
		for _c in $SCANOUT; do echo "	gated(DRM_IOCTL_$_c, SCANOUT_OP, \"$_c\");"; done
		for _c in $FREE; do echo "	free_cmd(DRM_IOCTL_$_c, \"$_c\");"; done
		cat <<'EOF2'
	{
		struct NvKmsKapiFunctionsTable kms = { .cbsdSeatAllowed = fake_allowed };
		unsigned int c = DRM_IOCTL_MODE_GETCONNECTOR;

		answer = 0; asked = 0;
		CHECK(nv_drm_seat_is_probe(c), "GETCONNECTOR is the probe command");
		CHECK(!nv_drm_seat_is_probe(DRM_IOCTL_MODE_GETCRTC), "GETCRTC is not");
		CHECK(nv_drm_seat_probe_refuses(&kms, c, 0, 1), "a master's forced probe is refused for a refused caller");
		CHECK(asked == 1 && asked_op == NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE, "asked as a display write");
		CHECK(!nv_drm_seat_probe_refuses(&kms, c, 3, 1), "an enumeration with a count is not gated");
		CHECK(!nv_drm_seat_probe_refuses(&kms, c, 0, 0), "a count_modes zero from a file that is not master is not gated");
		CHECK(!nv_drm_seat_probe_refuses(&kms, DRM_IOCTL_MODE_GETCRTC, 0, 1), "another command is not a probe");
		answer = 1;
		CHECK(!nv_drm_seat_probe_refuses(&kms, c, 0, 1), "a caller the seat allows may probe");
		kms.cbsdSeatAllowed = NULL;
		CHECK(nv_drm_seat_probe_refuses(&kms, c, 0, 1), "a table without the member refuses the probe");
		CHECK(nv_drm_seat_is_rmfb(DRM_IOCTL_MODE_RMFB), "RMFB is the removal command");
		CHECK(!nv_drm_seat_is_rmfb(DRM_IOCTL_MODE_ADDFB), "ADDFB is not");
		CHECK((c & NV_DRM_SEAT_IOCTL_NUMBER_MASK) == GETCONNECTOR_NUMBER, "GETCONNECTOR is the number the design names");
	}
EOF2
		# the table holds exactly the commands listed here
		_n=$(printf '%s\n' $GATED $DELEGATED $SCANOUT | wc -l | tr -d ' ')
		echo "	CHECK(NV_DRM_SEAT_GATE_COUNT == $_n, \"the table holds the listed commands and no other\");"
		echo "	CHECK(!nv_drm_seat_takes_display(NVKMS_KAPI_CBSD_SEAT_OP_SCANOUT_READ), \"a read of the scanout does not take the display\");"
		echo "	CHECK(!nv_drm_seat_takes_display(NVKMS_KAPI_CBSD_SEAT_OP_MASTER), \"becoming master does not take the display\");"
		echo "	CHECK(!nv_drm_seat_takes_display(NVKMS_KAPI_CBSD_SEAT_OP_COUNT), \"an unknown operation does not take the display\");"
		cat <<'EOF'
	if (failures == 0)
		printf("table ok\n");
	return failures != 0;
}
EOF
	} > "$1"
}

# table_problems <dir>: what is wrong with the header in <dir>/inc
table_problems() {
	probe_source "$1/probe.c"
	if ! cc -std=gnu11 -w -DDISPLAY_WRITE_OP=$OPNAME -DDELEGATE_OP=$DELEGATE_OPNAME -DSCANOUT_OP=$SCANOUT_OPNAME -I "$1/inc" -I "$PRISTINE/common/inc" -I "$PRISTINE/nvidia-drm" \
	    -I "$LIBDRM" -o "$1/probe" "$1/probe.c" > "$1/probe.err" 2>&1; then
		echo "the probe does not build: $(head -3 "$1/probe.err" | tr '\n' ' ')"
		return
	fi
	(ulimit -c 0; "$1/probe") > "$1/probe.out" 2>&1
	_rc=$?
	if [ "$_rc" -ne 0 ]; then
		echo "the probe fails (exit $_rc): $(head -5 "$1/probe.out" | tr '\n' ' ')"
	fi
}

# entry_problems <drv.c>: what is wrong with the check in nv_drm_ioctl()
entry_problems() {
	_t=$(pin_strip "$1" | awk '/^static long nv_drm_ioctl\(/ { on = 1 } on { print } on && /^}/ { exit }')
	if [ -z "$_t" ]; then
		echo "nv_drm_ioctl is not in nvidia-drm-drv.c"
		return
	fi
	pin_strip "$1" | grep -q '^#include "nv_drm_seat.h"$' ||
	    echo "nvidia-drm-drv.c does not include nv_drm_seat.h"
	_ask=$(printf '%s\n' "$_t" | grep -n '^    if (nv_drm_seat_refuses(nvKms, cmd)) {$' | head -1 | cut -d: -f1)
	_drm=$(printf '%s\n' "$_t" | grep -n 'drm_ioctl(filp, cmd, arg)' | head -1 | cut -d: -f1)
	if [ -z "$_ask" ]; then
		echo "nv_drm_ioctl does not ask the seat (nv_drm_seat_refuses(nvKms, cmd))"
		return
	fi
	if [ -z "$_drm" ]; then
		echo "nv_drm_ioctl does not call drm_ioctl"
		return
	fi
	if [ "$_ask" -ge "$_drm" ]; then
		echo "nv_drm_ioctl asks the seat after drm_ioctl"
	fi
	# the refusal: the body of the if is exactly "return -EPERM;"
	_body=$(printf '%s\n' "$_t" | awk -v at="$_ask" 'NR > at { if ($0 ~ /^    }$/) exit; print }' | sed 's/^ *//')
	[ "$_body" = 'return -EPERM;' ] ||
	    echo "the refusal of nv_drm_ioctl is '$_body', not return -EPERM;"
	# nothing but declarations before the check: no lookup, no allocation
	_before=$(printf '%s\n' "$_t" | head -n $((_ask - 1)) | tail -n +2)
	printf '%s\n' "$_before" | grep -q '(' && echo "nv_drm_ioctl calls something before it asks the seat"
	# the other statement returns of the function are drm_ioctl's answer
	_ret=$(printf '%s\n' "$_t" | grep -c 'return ')
	[ "$_ret" -eq 3 ] || echo "nv_drm_ioctl has $_ret returns, the two refusals and drm_ioctl's answer are three"
}

stage "$T/stage"
DRV=$T/stage/tree/nvidia-drm/nvidia-drm-drv.c

out=$(table_problems "$T/stage")
if [ -z "$out" ]; then
	ok "the table gates every display-changing command, no other, and asks the seat ($(tail -1 "$T/stage/probe.out"))"
else
	echo "$out"
	bad "the table of gated commands is wrong"
fi
out=$(entry_problems "$DRV")
if [ -z "$out" ]; then
	ok "nv_drm_ioctl asks the seat first, before drm_ioctl, and refuses with -EPERM"
else
	echo "$out"
	bad "the entry point does not hold the seat check"
fi
# ---------------------------------------------------------------------
# (d) planted defects: every one must turn a check red
# ---------------------------------------------------------------------

# hmutant <name> <perl on the header>: the table check must go red
hmutant() {
	stage "$T/m"
	perl -0pe "$2" "$REPO/src/nvidia-drm-seat/nv_drm_seat.h" > "$T/m/inc/nv_drm_seat.h"
	if cmp -s "$REPO/src/nvidia-drm-seat/nv_drm_seat.h" "$T/m/inc/nv_drm_seat.h"; then
		bad "the header mutant $1 changed nothing"
		return
	fi
	if [ -z "$(table_problems "$T/m")" ]; then
		bad "the header mutant $1 is not caught"
	else
		ok "the header mutant $1 is caught"
	fi
}

# dmutant <name> <perl on nvidia-drm-drv.c>: the entry pins must go red
dmutant() {
	perl -0pe "$2" "$DRV" > "$T/drv.mut"
	if cmp -s "$DRV" "$T/drv.mut"; then
		bad "the entry mutant $1 changed nothing"
		return
	fi
	if [ -z "$(entry_problems "$T/drv.mut")" ]; then
		bad "the entry mutant $1 is not caught"
	else
		ok "the entry mutant $1 is caught"
	fi
}

for _c in $GATED; do
	hmutant "$_c is dropped from the table" "s/^    \\{ DRM_IOCTL_$_c,[^\\n]*\\n//m"
done
for _c in $DELEGATED; do
	hmutant "$_c is dropped from the table" "s/^    \\{ DRM_IOCTL_$_c,[^\\n]*\\n//m"
done
for _c in $SCANOUT; do
	hmutant "$_c is dropped from the table" "s/^    \\{ DRM_IOCTL_$_c,[^\\n]*\\n//m"
done
hmutant "a delegation is asked as a display write" 's/(DRM_IOCTL_MODE_CREATE_LEASE,\s+)NVKMS_KAPI_CBSD_SEAT_OP_DELEGATE/$1NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE/'
hmutant "a delegation does not take the display" 's/ \|\|\n\s+op == NVKMS_KAPI_CBSD_SEAT_OP_DELEGATE;/;/'
hmutant "a read of the scanout takes the display" 's/(op == NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE) \|\|/$1 || op == NVKMS_KAPI_CBSD_SEAT_OP_SCANOUT_READ ||/'
hmutant "a gated command is asked as another operation" \
    's/(DRM_IOCTL_MODE_ATOMIC,\s+)NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE/$1NVKMS_KAPI_CBSD_SEAT_OP_MASTER/'
hmutant "the match needs the whole ioctl word" \
    's/ \& NV_DRM_SEAT_IOCTL_KEY_MASK//g'
hmutant "the match ignores the group" \
    's/NV_DRM_SEAT_IOCTL_KEY_MASK  0xffffu/NV_DRM_SEAT_IOCTL_KEY_MASK  0x00ffu/'
hmutant "the probe ignores whether the file is master" 's/ \|\| !is_master//'
hmutant "the probe ignores the count" 's/ \|\| count_modes != 0//'
hmutant "the probe answer is inverted" 's/(DISPLAY_WRITE\);\n\}\n\n\/\* RMFB)/$1/; s/return !kms->cbsdSeatAllowed\(NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE\)/return kms->cbsdSeatAllowed(NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE)/'
hmutant "RMFB is not recognized" 's/DRM_IOCTL_MODE_RMFB & NV_DRM_SEAT_IOCTL_KEY_MASK/DRM_IOCTL_MODE_ADDFB & NV_DRM_SEAT_IOCTL_KEY_MASK/'
hmutant "the decision is inverted in the header" \
    's/return !kms->cbsdSeatAllowed\(op\);/return kms->cbsdSeatAllowed(op);/'
hmutant "a table without the member lets the command through" \
    's/(if \(kms->cbsdSeatAllowed == NULL\) \{\n\s+return )1;/${1}0;/'
hmutant "an ungated command asks the seat" \
    's/(if \(!nv_drm_seat_gated\(cmd, &op\)\) \{\n\s+return )0;/${1}!kms->cbsdSeatAllowed(NVKMS_KAPI_CBSD_SEAT_OP_COUNT);/'
hmutant "the table is never searched past its first entry" \
    's/i < NV_DRM_SEAT_GATE_COUNT/i < 1/'

dmutant "the check is after drm_ioctl" \
    's/(    if \(nv_drm_seat_refuses\(nvKms, cmd\)\) \{\n        return -EPERM;\n    \}\n\n)(.*?)(    retcode = drm_ioctl\(filp, cmd, arg\);\n)/$2$3$1/s'
dmutant "the refusal is EACCES" \
    's/return -EPERM;/return -EACCES;/'
dmutant "the check is inverted" \
    's/if \(nv_drm_seat_refuses\(nvKms, cmd\)\)/if (!nv_drm_seat_refuses(nvKms, cmd))/'
dmutant "the check is deleted" \
    's/    if \(nv_drm_seat_refuses\(nvKms, cmd\)\) \{\n        return -EPERM;\n    \}\n\n//'
dmutant "the refusal returns something else too" \
    's/(    if \(nv_drm_seat_refuses\(nvKms, cmd\)\) \{\n)(        return -EPERM;)/$1        nv_drm_free(NULL);\n$2/'
dmutant "the check is nested in the revoke lease branch" \
    's/    if \(nv_drm_seat_refuses\(nvKms, cmd\)\) \{\n        return -EPERM;\n    \}\n\n((?:    \/\*[^\n]*\n    if \(nv_drm_cbsd_argument_refuses[^\n]*\n        return -EPERM;\n    \}\n\n)?(?:    \/\*[^\n]*\n    nv_drm_cbsd_take_display[^\n]*\n\n)?)(    if \(cmd == DRM_IOCTL_MODE_REVOKE_LEASE\) \{\n)/$1$2        if (nv_drm_seat_refuses(nvKms, cmd)) {\n            return -EPERM;\n        }\n/'
dmutant "the header is not included" \
    's/#include "nv_drm_seat.h"\n//'
dmutant "the check is not given the command" \
    's/nv_drm_seat_refuses\(nvKms, cmd\)/nv_drm_seat_refuses(nvKms, 0)/'

if [ "$failed" -ne 0 ]; then
	echo "drm_seat_write_test.sh: FAIL ($failed failures, $passed ok)"
	exit 1
fi
echo "drm_seat_write_test.sh: PASS ($passed checks)"
