#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcublas_cross_test.sh - a cross build of libcublas and libcublasLt: CROSS_TARGET and SYSROOT put the triple and the sysroot in the
# C flags, the CUDA flags (the host side of the .cu files) and the link flags (with lld and the directory of the target's libcudart);
# with CROSS_TARGET empty none of the three carries them.
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
export PATH LC_ALL=C
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
fail=0
ok() { echo "ok   $*"; }
no() { echo "FAIL $*"; fail=$((fail + 1)); }
val() { # val DIR VAR [VAR=VALUE...]
	d=$1; v=$2; shift 2
	( cd "$REPO/lib/libcublas/$d" && make -V "$v" CUDA_NATIVE_SDK=/sdk SDKINC=/inc CUDA_SDK_PATH=/sdk "$@" 2> /dev/null )
}
T=x86_64-unknown-freebsd16.0
for d in . lt; do
	for v in CFLAGS CUDAFLAGS LDFLAGS; do
		f=$(val $d $v)
		case $f in *--target=*|*--sysroot=*) no "$d: $v carries a target without CROSS_TARGET: $f" ;; *) ok "$d: $v has no target without CROSS_TARGET" ;; esac
		f=$(val $d $v CROSS_TARGET=$T SYSROOT=/sr CROSS_LIBDIR=/xl)
		case $f in
		*--target=$T*--sysroot=/sr*) ok "$d: $v carries the triple and the sysroot" ;;
		*) no "$d: $v with CROSS_TARGET is '$f'" ;;
		esac
	done
	f=$(val $d LDFLAGS CROSS_TARGET=$T SYSROOT=/sr CROSS_LIBDIR=/xl)
	case $f in *-fuse-ld=lld*-L/xl*) ok "$d: the link uses lld and the target's library directory" ;; *) no "$d: LDFLAGS lacks lld or -L/xl: $f" ;; esac
done
# a target with no sysroot is refused by name, in both Makefiles
for d in . lt; do
	if ( cd "$REPO/lib/libcublas/$d" && make -V CFLAGS CROSS_TARGET=$T CUDA_NATIVE_SDK=/sdk SDKINC=/inc CUDA_SDK_PATH=/sdk > /dev/null 2> "${TMPDIR:-/tmp}/cross.err.$$" ); then
		no "$d: CROSS_TARGET without SYSROOT is accepted"
	elif grep -q 'CROSS_TARGET needs SYSROOT' "${TMPDIR:-/tmp}/cross.err.$$"; then
		ok "$d: CROSS_TARGET without SYSROOT is refused, and says why"
	else
		no "$d: CROSS_TARGET without SYSROOT fails without the reason"
	fi
	rm -f "${TMPDIR:-/tmp}/cross.err.$$"
done
[ "$fail" -eq 0 ] && echo "libcublas_cross_test: PASS" || echo "libcublas_cross_test: $fail FAILED"
[ "$fail" -eq 0 ]
