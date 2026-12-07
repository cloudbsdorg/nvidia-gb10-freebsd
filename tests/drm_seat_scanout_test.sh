#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# drm_seat_scanout_test.sh - Track #2375: a scanned-out buffer is the screen
# of the session that owns the display, and reading it back needs the seat.
#
# The mark: every atomic update marks the DRM objects of every plane of every
# framebuffer it shows (cbsdScanout in struct nv_drm_gem_object), before the
# configuration is applied, and never clears the mark.  The gates, on the DRM
# object and the file operations (not in the memory below them): mmap, the
# PRIME export, the two NVIDIA GEM export ioctls, and the CRC ioctls through
# the gate table.  An unmarked buffer passes every gate whatever the seat says.
#
#   (a) the helper header nv_drm_seat_scanout.h in user space;
#   (b) the mark function, cut out of the patched nvidia-drm-modeset.c and
#       run against fakes (tests/data/nvidia_drm_seat_mark_harness.c);
#   (c) pins on the patched sources: the mark call sits before the swap and
#       the apply in the atomic update, nothing clears it, each gate sits
#       before the call that reads and refuses with -EPERM;
#   (d) every check against planted defects.
#
# Run: sh tests/drm_seat_scanout_test.sh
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
HARNESS=$TESTSDIR/data/nvidia_drm_seat_mark_harness.c

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/drm-seat-scanout.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

[ -f "$PRISTINE/nvidia-drm/nvidia-drm-gem.c" ] || { echo "FAIL: missing the driver sources under $PRISTINE (set GB10_WORK)"; exit 1; }

# stage: every patched file of the gates
FILES="nvidia-drm-fb.c nvidia-drm-gem.c nvidia-drm-gem.h nvidia-drm-gem-nvkms-memory.c nvidia-drm-gem-dma-buf.c nvidia-drm-drv.c nvidia-drm-modeset.c"
mkdir -p "$T/tree/nvidia-drm" "$T/tree/common/inc" "$T/inc"
for _f in $FILES; do
	cp "$PRISTINE/nvidia-drm/$_f" "$T/tree/nvidia-drm/$_f"
	PATCH_FUZZ=0 apply_series_files "$REPO/patches/freebsd" "$T/tree" "nvidia-drm/$_f" || { echo "FAIL the patches of $_f do not apply"; exit 1; }
done
cp "$PRISTINE/common/inc/nvkms-kapi.h" "$T/tree/common/inc/"
PATCH_FUZZ=0 apply_series_files "$REPO/patches/freebsd" "$T/tree" common/inc/nvkms-kapi.h || { echo "FAIL the KAPI header patch does not apply"; exit 1; }
cp "$T/tree/common/inc/nvkms-kapi.h" "$T/inc/"
D=$T/tree/nvidia-drm

# --- (a) the helper header -------------------------------------------------
cat > "$T/probe.c" <<'EOF'
#include <stdio.h>
#include "nvkms-kapi.h"
#include "nv_drm_seat_scanout.h"

static int asked;
static enum NvKmsKapiCbsdSeatOp asked_op;
static int answer;
static NvBool fake(enum NvKmsKapiCbsdSeatOp op) { asked++; asked_op = op; return answer; }
static int failures;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s\n", m); failures++; } } while (0)

int main(void)
{
	struct NvKmsKapiFunctionsTable kms = { .cbsdSeatAllowed = fake };

	answer = 0; asked = 0;
	CHECK(!nv_drm_seat_scanout_refuses(&kms, 0), "an unmarked buffer passes a refusing seat");
	CHECK(asked == 0, "and the seat is not asked");
	kms.cbsdSeatAllowed = NULL;
	CHECK(!nv_drm_seat_scanout_refuses(&kms, 0), "an unmarked buffer passes a table without the member");
	kms.cbsdSeatAllowed = fake;
	answer = 1; asked = 0;
	CHECK(!nv_drm_seat_scanout_refuses(&kms, 1), "a marked buffer passes for a caller the seat allows");
	CHECK(asked == 1 && asked_op == NVKMS_KAPI_CBSD_SEAT_OP_SCANOUT_READ, "as a scanout read, asked once");
	answer = 0;
	CHECK(nv_drm_seat_scanout_refuses(&kms, 1), "a marked buffer is refused for a caller the seat refuses");
	kms.cbsdSeatAllowed = NULL;
	CHECK(nv_drm_seat_scanout_refuses(&kms, 1), "a marked buffer is refused by a table without the member");
	if (!failures) printf("scanout helper ok\n");
	return failures != 0;
}
EOF
helper_problems() {
	mkdir -p "$T/hh"
	cp "$1" "$T/hh/nv_drm_seat_scanout.h"
	cc -std=gnu11 -w -I "$T/hh" -I "$T/inc" -I "$PRISTINE/common/inc" -o "$T/hh/p" "$T/probe.c" > "$T/hh/b.out" 2>&1 || { echo "the probe does not build: $(head -2 "$T/hh/b.out" | tr '\n' ' ')"; return; }
	"$T/hh/p" > "$T/hh/r.out" 2>&1 || echo "the helper is wrong: $(head -3 "$T/hh/r.out" | tr '\n' ' ')"
}
HDR=$REPO/src/nvidia-drm-seat/nv_drm_seat_scanout.h
out=$(helper_problems "$HDR")
[ -z "$out" ] && ok "the helper refuses exactly the marked buffers the seat refuses" || { echo "$out"; bad "the helper is wrong"; }

# --- (b) the mark ------------------------------------------------------------
extract_mark() {
	awk '/^static void nv_drm_cbsd_mark_scanout\(/ { on = 1 } on { print } on && /^}/ { exit }' "$1" > "$2"
	[ -s "$2" ]
}
mark_problems() {
	rm -rf "$T/mk"; mkdir -p "$T/mk"
	extract_mark "$1" "$T/mk/mark.inc" || { echo "nv_drm_cbsd_mark_scanout is not in nvidia-drm-modeset.c"; return; }
	cc -std=gnu11 -w -I "$T/mk" -o "$T/mk/h" "$HARNESS" > "$T/mk/b.out" 2>&1 || { echo "the mark harness does not build: $(head -2 "$T/mk/b.out" | tr '\n' ' ')"; return; }
	{ (ulimit -c 0; "$T/mk/h") > "$T/mk/r.out" 2>&1; } 2>/dev/null || echo "the mark harness fails: $(head -3 "$T/mk/r.out" | tr '\n' ' ')"
}
out=$(mark_problems "$D/nvidia-drm-modeset.c")
[ -z "$out" ] && ok "the mark covers every plane of every framebuffer and is never cleared ($(tail -1 "$T/mk/r.out"))" || { echo "$out"; bad "the mark is wrong"; }

# --- (c) pins ----------------------------------------------------------------
fn_body() { pin_strip "$1" | awk -v p="$2" 'index($0, p) == 1 { on = 1 } on { print } on && /^}/ { exit }'; }
line_of() { printf '%s\n' "$1" | grep -n -F -- "$2" | head -1 | cut -d: -f1; }

pins_problems() {
	# $1 dir with the patched files
	_c=$(fn_body "$1/nvidia-drm-modeset.c" "int nv_drm_atomic_commit(")
	_m=$(line_of "$_c" "nv_drm_cbsd_mark_scanout(state);")
	_s=$(line_of "$_c" "drm_atomic_helper_swap_state(state, false")
	_a=$(line_of "$_c" "nv_drm_atomic_apply_modeset_config(")
	if [ -z "$_m" ]; then echo "the atomic update does not mark what it shows"
	elif [ -z "$_s" ] || [ "$_m" -ge "$_s" ]; then echo "the mark is set after the state swap"
	elif [ -z "$_a" ] || [ "$_m" -ge "$_a" ]; then echo "the mark is set after the configuration is applied"
	fi
	[ "$(printf '%s\n' "$_c" | grep -c 'nv_drm_cbsd_mark_scanout(state);')" -eq 1 ] || echo "the atomic update marks more than once or never"
	for _f in nvidia-drm-gem.c nvidia-drm-gem-nvkms-memory.c nvidia-drm-gem-dma-buf.c nvidia-drm-modeset.c nvidia-drm-fb.c; do
		[ -f "$1/$_f" ] && pin_strip "$1/$_f" | grep -Eq 'cbsdScanout[[:space:]]*=[[:space:]]*(NV_FALSE|0|false)' && echo "$_f clears the scanout mark"
	done
	# a buffer is marked when it is added as a framebuffer
	_b=$(fn_body "$1/nvidia-drm-fb.c" "static struct nv_drm_framebuffer *nv_drm_framebuffer_alloc(")
	printf '%s\n' "$_b" | tr '\n' ' ' | tr -s ' ' | grep -Fq 'nv_fb->base.obj[i] = &nv_gem->base; nv_gem->cbsdScanout = NV_TRUE; }' || echo "nv_drm_framebuffer_alloc does not mark each buffer it adds as a framebuffer"
	# mmap
	_b=$(fn_body "$1/nvidia-drm-gem.c" "int nv_drm_mmap(")
	_g=$(line_of "$_b" "if (nv_drm_seat_scanout_refuses(nvKms, nv_gem->cbsdScanout)) {")
	_o=$(line_of "$_b" "ret = nv_gem->ops->mmap(nv_gem, vma);")
	if [ -z "$_g" ]; then echo "nv_drm_mmap has no scanout gate"
	elif [ -z "$_o" ] || [ "$_g" -ge "$_o" ]; then echo "nv_drm_mmap maps before it asks the seat"
	fi
	printf '%s\n' "$_b" | tr '\n' ' ' | tr -s ' ' | grep -Fq 'cbsdScanout)) { ret = -EPERM; goto done; }' || echo "nv_drm_mmap does not refuse with -EPERM and leave through done"
	# PRIME export
	_b=$(fn_body "$1/nvidia-drm-gem.c" "struct dma_buf *nv_drm_gem_prime_export(")
	printf '%s\n' "$_b" | tr '\n' ' ' | tr -s ' ' | grep -Fq 'cbsdScanout)) { return ERR_PTR(-EPERM); } return drm_gem_prime_export(gem, flags);' || echo "the PRIME export wrapper does not refuse a marked buffer with -EPERM and export the others"
	pin_strip "$1/nvidia-drm-gem.c" | grep -q '\.export  = nv_drm_gem_prime_export,' || echo "the GEM funcs table does not use the PRIME export wrapper"
	pin_strip "$1/nvidia-drm-drv.c" | grep -q '\.gem_prime_export       = nv_drm_gem_prime_export,' || echo "the driver callback does not use the PRIME export wrapper"
	# the handle gate (GETFB, GEM_OPEN, PRIME import)
	_b=$(fn_body "$1/nvidia-drm-gem.c" "static int nv_drm_gem_cbsd_open(")
	printf '%s\n' "$_b" | tr '\n' ' ' | tr -s ' ' | grep -Fq 'to_nv_gem_object(gem)->cbsdScanout)) { return -EPERM; } return 0; }' || echo "the GEM open hook does not refuse a marked buffer with -EPERM"
	pin_strip "$1/nvidia-drm-gem.c" | tr '\n' ' ' | tr -s ' ' | grep -Fq '#if defined(NV_DRM_GEM_OBJECT_FUNCS_HAS_OPEN) .open = nv_drm_gem_cbsd_open, #endif' || echo "the GEM funcs table does not install the open hook under its conftest"
	# the arguments the seat gates
	_ioc=$(fn_body "$1/nvidia-drm-drv.c" "static long nv_drm_ioctl(")
	_t=$(line_of "$_ioc" "nv_drm_seat_refuses(nvKms, cmd)")
	_x=$(line_of "$_ioc" "if (nv_drm_cbsd_argument_refuses(dev, file_priv, cmd, arg)) {")
	_k=$(line_of "$_ioc" "nv_drm_cbsd_take_display(dev, file_priv, cmd);")
	if [ -z "$_x" ]; then echo "nv_drm_ioctl does not gate the requests that carry their own argument"
	elif [ -z "$_t" ] || [ "$_x" -le "$_t" ]; then echo "the argument gate runs before the table gate"
	elif [ -z "$_k" ] || [ "$_x" -ge "$_k" ]; then echo "the display is taken before the argument gate"
	fi
	printf '%s\n' "$_ioc" | tr '\n' ' ' | tr -s ' ' | grep -Fq 'if (nv_drm_cbsd_argument_refuses(dev, file_priv, cmd, arg)) { return -EPERM; }' || echo "the argument gate does not refuse with -EPERM"
	_a=$(fn_body "$1/nvidia-drm-drv.c" "static bool nv_drm_cbsd_argument_refuses(")
	printf '%s\n' "$_a" | tr '\n' ' ' | tr -s ' ' | grep -Fq 'return nv_drm_seat_probe_refuses(nvKms, cmd, conn.count_modes, nv_drm_cbsd_file_is_master(file_priv));' || echo "the probe gate does not use count_modes and the master state"
	[ "$(printf '%s\n' "$_a" | grep -c 'refused = ')" -eq 2 ] || echo "the RMFB gate sets its verdict anywhere but in the loop"
	printf '%s\n' "$_a" | tr '\n' ' ' | tr -s ' ' | grep -Fq 'for (i = 0; i < fb->format->num_planes; i++) { if (fb->obj[i] != NULL && nv_drm_seat_scanout_refuses( nvKms, to_nv_gem_object(fb->obj[i])->cbsdScanout)) { refused = true; } } drm_framebuffer_put(fb); return refused;' || echo "the RMFB gate does not look at every plane object and drop its reference"
	# every ioctl entry of the file operations meets the gated preamble, 64-bit and 32-bit
	_fops=$(pin_strip "$1/nvidia-drm-drv.c" | awk '/^static const struct file_operations nv_drm_fops = \{/ { on = 1 } on { print } on && /^\};/ { exit }' | tr '\n' ' ' | tr -s ' ')
	case $_fops in *'.unlocked_ioctl = nv_drm_ioctl,'*) ;; *) echo "nv_drm_fops: unlocked_ioctl is not nv_drm_ioctl" ;; esac
	case $_fops in *'#if defined(CONFIG_COMPAT) .compat_ioctl = nv_drm_compat_ioctl, #endif'*) ;; *) echo "nv_drm_fops: compat_ioctl is not nv_drm_compat_ioctl under CONFIG_COMPAT" ;; esac
	case $_fops in *'= drm_ioctl'*|*'= drm_compat_ioctl'*) echo "nv_drm_fops: an entry reaches the DRM core without the preamble" ;; esac
	_cw=$(fn_body "$1/nvidia-drm-drv.c" "static long nv_drm_compat_ioctl(")
	_cp=$(line_of "$_cw" "if (nv_drm_seat_refuses(nvKms, cmd)) {")
	_ca=$(line_of "$_cw" "if (nv_drm_cbsd_argument_refuses(dev, file_priv, cmd, arg)) {")
	_ck=$(line_of "$_cw" "nv_drm_cbsd_take_display(dev, file_priv, cmd);")
	_cd=$(line_of "$_cw" "return drm_compat_ioctl(filp, cmd, arg);")
	if [ -z "$_cw" ]; then echo "there is no nv_drm_compat_ioctl"
	elif [ -z "$_cp" ] || [ -z "$_ca" ] || [ -z "$_ck" ] || [ -z "$_cd" ]; then echo "nv_drm_compat_ioctl lacks a step of the gated preamble"
	elif [ "$_cp" -ge "$_ca" ] || [ "$_ca" -ge "$_ck" ] || [ "$_ck" -ge "$_cd" ]; then echo "nv_drm_compat_ioctl runs the preamble out of order"
	fi
	printf '%s\n' "$_cw" | tr '\n' ' ' | tr -s ' ' | grep -Fq 'if (nv_drm_seat_refuses(nvKms, cmd)) { return -EPERM; }' || echo "nv_drm_compat_ioctl does not refuse a gated command with -EPERM"
	[ "$(pin_strip "$1/nvidia-drm-drv.c" | grep -c '[^_a-z]drm_compat_ioctl(')" -eq 1 ] || echo "drm_compat_ioctl is called from more than the compat wrapper"
	# the two export ioctls
	_b=$(fn_body "$1/nvidia-drm-gem-nvkms-memory.c" "int nv_drm_gem_export_nvkms_memory_ioctl(")
	_g=$(line_of "$_b" "if (nv_drm_seat_scanout_refuses(nvKms, nv_nvkms_memory->base.cbsdScanout)) {")
	_o=$(line_of "$_b" "nvKms->exportMemory(")
	if [ -z "$_g" ]; then echo "the NVKMS memory export has no scanout gate"
	elif [ -z "$_o" ] || [ "$_g" -ge "$_o" ]; then echo "the NVKMS memory export exports before it asks the seat"
	fi
	printf '%s\n' "$_b" | tr '\n' ' ' | tr -s ' ' | grep -Fq 'cbsdScanout)) { ret = -EPERM; goto done; }' || echo "the NVKMS memory export does not refuse with -EPERM"
	_b=$(fn_body "$1/nvidia-drm-gem-dma-buf.c" "int nv_drm_gem_export_dmabuf_memory_ioctl(")
	_g=$(line_of "$_b" "if (nv_drm_seat_scanout_refuses(nvKms, nv_dma_buf->base.cbsdScanout)) {")
	_o=$(line_of "$_b" "nvKms->exportMemory(")
	_l=$(line_of "$_b" "nv_drm_gem_object_dma_buf_lookup(")
	if [ -z "$_g" ]; then echo "the DMA-BUF memory export has no scanout gate"
	elif [ -z "$_l" ] || [ "$_g" -le "$_l" ]; then echo "the DMA-BUF memory export asks before the lookup"
	elif [ -z "$_o" ] || [ "$_g" -ge "$_o" ]; then echo "the DMA-BUF memory export exports before it asks the seat"
	fi
	printf '%s\n' "$_b" | tr '\n' ' ' | tr -s ' ' | grep -Fq 'cbsdScanout)) { ret = -EPERM; goto done; }' || echo "the DMA-BUF memory export does not refuse with -EPERM"
}
out=$(pins_problems "$D")
[ -z "$out" ] && ok "the mark precedes the swap and the apply; mmap, PRIME export and both export ioctls refuse a marked buffer with -EPERM before they read" || { echo "$out"; bad "the gates are wrong"; }

# --- (d) planted defects -------------------------------------------------------
hmutant() {
	perl -0pe "$2" "$HDR" > "$T/h.mut"
	cmp -s "$HDR" "$T/h.mut" && { bad "the helper mutant $1 changed nothing"; return; }
	[ -z "$(helper_problems "$T/h.mut")" ] && bad "the helper mutant $1 is not caught" || ok "the helper mutant $1 is caught"
}
mmutant() {
	perl -0pe "$2" "$D/nvidia-drm-modeset.c" > "$T/m.mut"
	cmp -s "$D/nvidia-drm-modeset.c" "$T/m.mut" && { bad "the mark mutant $1 changed nothing"; return; }
	[ -z "$(mark_problems "$T/m.mut")" ] && bad "the mark mutant $1 is not caught" || ok "the mark mutant $1 is caught"
}
# pmutant <name> <file> <perl>: the pins go red
pmutant() {
	rm -rf "$T/pm"; mkdir -p "$T/pm"; cp "$D"/*.c "$D"/*.h "$T/pm/"
	perl -0pe "$3" "$D/$2" > "$T/pm/$2"
	cmp -s "$D/$2" "$T/pm/$2" && { bad "the pin mutant $1 changed nothing"; return; }
	[ -z "$(pins_problems "$T/pm")" ] && bad "the pin mutant $1 is not caught" || ok "the pin mutant $1 is caught"
}

hmutant "an unmarked buffer asks the seat" 's/if \(!marked\) \{\n        return 0;\n    \}\n//'
hmutant "a marked buffer passes a table without the member" 's/(kms->cbsdSeatAllowed == NULL\) \{\n        return )1;/${1}0;/'
hmutant "the decision is inverted" 's/return !kms->cbsdSeatAllowed\(/return kms->cbsdSeatAllowed(/'
hmutant "the wrong operation is asked" 's/NVKMS_KAPI_CBSD_SEAT_OP_SCANOUT_READ/NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE/'
mmutant "the first plane of a framebuffer only" 's/j < fb->format->num_planes/j < 1/'
mmutant "a framebuffer without a second plane is not skipped but dereferenced" 's/            if \(fb->obj\[j\] != NULL\) \{\n                (to_nv_gem_object\(fb->obj\[j\]\)->cbsdScanout = NV_TRUE;)\n            \}/                $1/'
mmutant "the mark is cleared at the next update" 's/(    int i;\n\n)(    for_each_new_plane_in_state)/$1    \{ int k; for (k = 0; k < 8; k++) (void)k; \}\n$2/; s/NV_TRUE;/NV_TRUE; if (plane_state->fb->format->num_planes == 1) to_nv_gem_object(fb->obj[j])->cbsdScanout = NV_FALSE;/'
mmutant "the disabled plane is dereferenced" 's/        if \(fb == NULL\) \{\n            continue;\n        \}\n//'
pmutant "the mark is set after the swap" nvidia-drm-modeset.c 's/    \/\* CloudBSD \(Track #2375\): what is about to be shown is marked first\. \*\/\n    nv_drm_cbsd_mark_scanout\(state\);\n\n//; s/(    ret = drm_atomic_helper_swap_state\(state, false \/\* stall \*\/\);\n)/$1    nv_drm_cbsd_mark_scanout(state);\n/'
pmutant "the mark is never set" nvidia-drm-modeset.c 's/    nv_drm_cbsd_mark_scanout\(state\);\n//'
pmutant "the mark is cleared in the framebuffer code" nvidia-drm-gem.c 's/(    nv_gem->nv_dev = nv_dev;\n)/$1    nv_gem->cbsdScanout = NV_FALSE;\n/'
pmutant "a buffer added as a framebuffer is not marked" nvidia-drm-fb.c 's/        \/\*\n         \* CloudBSD \(Track #2375\): a buffer added as a framebuffer.*?nv_gem->cbsdScanout = NV_TRUE;\n//s'

pmutant "mmap maps before it asks" nvidia-drm-gem.c 's/(    if \(nv_drm_seat_scanout_refuses\(nvKms, nv_gem->cbsdScanout\)\) \{\n        ret = -EPERM;\n        goto done;\n    \}\n\n)(    ret = nv_gem->ops->mmap\(nv_gem, vma\);\n)/$2$1/'
pmutant "mmap has no gate" nvidia-drm-gem.c 's/    if \(nv_drm_seat_scanout_refuses\(nvKms, nv_gem->cbsdScanout\)\) \{\n        ret = -EPERM;\n        goto done;\n    \}\n\n//'
pmutant "mmap refuses with EACCES" nvidia-drm-gem.c 's/(nv_gem->cbsdScanout\)\) \{\n        ret = )-EPERM;/$1-EACCES;/'
pmutant "the PRIME export is the stock one" nvidia-drm-gem.c 's/\.export  = nv_drm_gem_prime_export,/.export  = drm_gem_prime_export,/'
pmutant "the PRIME wrapper exports a marked buffer" nvidia-drm-gem.c 's/return ERR_PTR\(-EPERM\);/return drm_gem_prime_export(gem, flags);/'
pmutant "the driver callback is the stock export" nvidia-drm-drv.c 's/\.gem_prime_export       = nv_drm_gem_prime_export,/.gem_prime_export       = drm_gem_prime_export,/'
pmutant "the NVKMS memory export has no gate" nvidia-drm-gem-nvkms-memory.c 's/    if \(nv_drm_seat_scanout_refuses\(nvKms, nv_nvkms_memory->base\.cbsdScanout\)\) \{\n        ret = -EPERM;\n        goto done;\n    \}\n\n//'
pmutant "the NVKMS memory export refuses with EINVAL" nvidia-drm-gem-nvkms-memory.c 's/(nv_nvkms_memory->base\.cbsdScanout\)\) \{\n        ret = )-EPERM;/$1-EINVAL;/'
pmutant "the DMA-BUF memory export has no gate" nvidia-drm-gem-dma-buf.c 's/    if \(nv_drm_seat_scanout_refuses\(nvKms, nv_dma_buf->base\.cbsdScanout\)\) \{\n        ret = -EPERM;\n        goto done;\n    \}\n\n//'
pmutant "the DMA-BUF memory export asks about nothing it looked up" nvidia-drm-gem-dma-buf.c 's/nv_dma_buf->base\.cbsdScanout/0/'

pmutant "the compat entry is the stock one" nvidia-drm-drv.c 's/\.compat_ioctl   = nv_drm_compat_ioctl,/.compat_ioctl   = drm_compat_ioctl,/'
pmutant "the compat wrapper is removed" nvidia-drm-drv.c 's/#if defined\(CONFIG_COMPAT\)\n\/\*\n \* CloudBSD \(Track #2375\): the 32-bit entry.*?\n#endif\n\n//s; s/nv_drm_compat_ioctl,/drm_compat_ioctl,/'
pmutant "the compat wrapper does not take the display" nvidia-drm-drv.c 's/(static long nv_drm_compat_ioctl.*?)    nv_drm_cbsd_take_display\(dev, file_priv, cmd\);\n/$1/s'
pmutant "the compat wrapper skips the argument gate" nvidia-drm-drv.c 's/(static long nv_drm_compat_ioctl.*?)    if \(nv_drm_cbsd_argument_refuses\(dev, file_priv, cmd, arg\)\) \{\n        return -EPERM;\n    \}\n/$1/s'
pmutant "the compat wrapper skips the table gate" nvidia-drm-drv.c 's/(static long nv_drm_compat_ioctl.*?)    if \(nv_drm_seat_refuses\(nvKms, cmd\)\) \{\n        return -EPERM;\n    \}\n/$1/s'
pmutant "the compat wrapper takes the display before the gates" nvidia-drm-drv.c 's/(static long nv_drm_compat_ioctl.*?\n)(    if \(nv_drm_seat_refuses)/$1    nv_drm_cbsd_take_display(dev, file_priv, cmd);\n$2/s'
pmutant "the unlocked entry is the stock one" nvidia-drm-drv.c 's/\.unlocked_ioctl = nv_drm_ioctl,/.unlocked_ioctl = drm_ioctl,/'

pmutant "the GEM open hook lets a marked buffer through" nvidia-drm-gem.c 's/(to_nv_gem_object\(gem\)->cbsdScanout\)\) \{\n        return )-EPERM;/${1}0;/'
pmutant "the GEM open hook is not installed" nvidia-drm-gem.c 's/#if defined\(NV_DRM_GEM_OBJECT_FUNCS_HAS_OPEN\)\n    \.open = nv_drm_gem_cbsd_open,\n#endif\n//'
pmutant "the argument gate is missing" nvidia-drm-drv.c 's/\n    \/\* Requests the seat gates by what they carry[^\n]*\n    if \(nv_drm_cbsd_argument_refuses\(dev, file_priv, cmd, arg\)\) \{\n        return -EPERM;\n    \}\n//'
pmutant "the argument gate refuses with EACCES" nvidia-drm-drv.c 's/(nv_drm_cbsd_argument_refuses\(dev, file_priv, cmd, arg\)\) \{\n        return )-EPERM;/$1-EACCES;/'
pmutant "the probe gate forgets the master state" nvidia-drm-drv.c 's/nv_drm_cbsd_file_is_master\(file_priv\)\);\n    \}/1);\n    }/'
pmutant "the probe gate passes a zero count" nvidia-drm-drv.c 's/conn\.count_modes,/0,/'
pmutant "the RMFB gate looks at the first plane only" nvidia-drm-drv.c 's/i < fb->format->num_planes; i\+\+\) \{\n            if \(fb->obj/i < 1; i++) {\n            if (fb->obj/'
pmutant "the RMFB gate leaks the framebuffer reference" nvidia-drm-drv.c 's/        drm_framebuffer_put\(fb\);\n//'
pmutant "the RMFB gate refuses every removal" nvidia-drm-drv.c 's/(        for \(i = 0; i < fb->format->num_planes; i\+\+\) \{\n)/        refused = true;\n$1/'

# --- (e) the documentation names what the gates do ----------------------------
MAN=$REPO/man/nvidia.4
doc_problems() {
	_m=$1
	for _w in 'The DRM path' DRM_IOCTL_MODE_SETCRTC DRM_IOCTL_MODE_ATOMIC DRM_IOCTL_MODE_PAGE_FLIP \
	    DRM_IOCTL_MODE_GETCONNECTOR DRM_IOCTL_MODE_CREATE_LEASE DRM_IOCTL_NVIDIA_GRANT_PERMISSIONS \
	    DRM_IOCTL_NVIDIA_GET_CRTC_CRC32 DRM_IOCTL_NVIDIA_GET_CRTC_CRC32_V2 DRM_IOCTL_NVIDIA_GEM_EXPORT_NVKMS_MEMORY \
	    DRM_IOCTL_NVIDIA_GEM_EXPORT_DMABUF_MEMORY DRM_IOCTL_MODE_RMFB DRM_IOCTL_MODE_GETFB \
	    DRM_IOCTL_SET_MASTER 'through DRM' 'releases the modeset ownership' 'GETFB2' 'is not gated'; do
		grep -Fq -- "$_w" "$_m" || echo "the manual page does not say: $_w"
	done
	grep -Fq 'and no other path to the display' "$_m" && echo "the manual page still says the section covers no other path"
	grep -q 'EPERM' "$_m" || echo "the manual page does not name EPERM"
}
out=$(doc_problems "$MAN")
[ -z "$out" ] && ok "the manual page names the gated commands, EPERM, the log line, the master rule and the handover" || { echo "$out"; bad "the manual page is incomplete"; }
perl -0pe 's/DRM_IOCTL_MODE_RMFB/RMFB_GONE/g' "$MAN" > "$T/man.mut"
[ -z "$(doc_problems "$T/man.mut")" ] && bad "a manual page without RMFB passes" || ok "a manual page without RMFB is seen"
perl -0pe 's/through DRM/by DRM/g' "$MAN" > "$T/man.mut"
[ -z "$(doc_problems "$T/man.mut")" ] && bad "a manual page without the log wording passes" || ok "a manual page without the log wording is seen"
(printf '%s\n' 'and no other path to the display'; cat "$MAN") > "$T/man.mut"
[ -z "$(doc_problems "$T/man.mut")" ] && bad "the old coverage sentence passes" || ok "the old coverage sentence is seen"
(cd "$REPO" && mandoc -T lint man/nvidia.4 2>&1 | grep -v 'STYLE' | grep -q .) && bad "mandoc lint finds a warning in the manual page" || ok "mandoc -T lint is clean (style notes aside)"

if [ "$failed" -ne 0 ]; then
	echo "drm_seat_scanout_test.sh: FAIL ($failed failures, $passed ok)"
	exit 1
fi
echo "drm_seat_scanout_test.sh: PASS ($passed checks)"
