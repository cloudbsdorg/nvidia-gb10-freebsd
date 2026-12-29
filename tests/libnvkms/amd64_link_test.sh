#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# Cross-link the actual shared libraries and CLI against an extracted amd64
# FreeBSD base distribution. A native amd64 run links them in the host suite.

set -eu
repo=$1
obj=$2
sysroot=$3
# The value is substituted into make recipes as part of the compiler command.
case "$sysroot" in
/*) ;;
*) printf '%s\n' 'amd64 sysroot must be an absolute path' >&2; exit 1 ;;
esac
case "$sysroot" in
*[!A-Za-z0-9_./-]*)
	printf '%s\n' 'amd64 sysroot must use plain path characters' >&2
	exit 1 ;;
esac
[ -d "$sysroot" ] || { printf '%s\n' 'amd64 sysroot directory is missing' >&2; exit 1; }
cc="/usr/bin/cc --target=x86_64-unknown-freebsd --sysroot=$sysroot"
mkdir -p "$obj/rm" "$obj/kms" "$obj/info"

cross_make() {
	dir=$1
	MAKEOBJDIR=$obj/$2
	export MAKEOBJDIR
	shift 2
	make -C "$repo/$dir" MACHINE=amd64 MACHINE_ARCH=amd64 CC="$cc" \
	    MK_DEBUG_FILES=no "$@"
}
cross_make lib/libnvrm rm
cross_make lib/libnvkms kms LIBNVRM_OBJ="$obj/rm"
# The all target also executes the CLI. Here the host compiler only links it.
cross_make lib/libnvkms/nvkms-info info LIBNVKMS_OBJ="$obj/kms" \
    LIBNVRM_OBJ="$obj/rm" nvkms-info

for binary in "$obj/rm/libnvrm.so.1" "$obj/kms/libnvkms.so.1" "$obj/info/nvkms-info"; do
	readelf -h "$binary" | awk '
	    /Machine:/ { found = ($0 ~ /X86-64|x86-64/) }
	    END { exit !found }'
done
readelf -d "$obj/info/nvkms-info" | awk '
    /NEEDED.*libnvkms\.so\.1/ { found = 1 }
    END { exit !found }'
