#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# linux_bridge_kit_test.sh, part 3 of 4: nvkms probe
# Sourced by linux_bridge_kit_test.sh; not a program of its own.
#

# ---- the Linux NVKMS probe: its logic on the host against a fake syscall layer (the real one is a raw
# Linux system call and cannot run here). The ioctl command is _IOWR('m', 0, 16 bytes) in Linux's encoding.
PH=$TMPD/probe_host
mkdir -p "$PH"
cat > "$PH/harness.c" <<'EOT'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int probe_main(void);
static long open_ret, ioctl_ret;
static unsigned long seen_cmd;
static unsigned int seen_inner, seen_size;
static unsigned long long seen_addr;
static char seen_path[64];
long probe_sys_openat(long d, const char *path, long f, long m) { strncpy(seen_path, path, sizeof(seen_path) - 1); return (open_ret); }
long probe_sys_ioctl(long fd, unsigned long cmd, void *arg) {
	unsigned int *u = arg;
	seen_cmd = cmd; seen_inner = u[0]; seen_size = u[1];
	memcpy(&seen_addr, u + 2, 8);
	return (ioctl_ret);
}
long probe_sys_write(long fd, const char *b, unsigned long l) { return ((long)fwrite(b, 1, l, stdout)); }
void probe_sys_exit(long s) { exit((int)s); }
int main(int argc, char **argv) {
	int rc;
	open_ret = atol(argv[1]); ioctl_ret = atol(argv[2]);
	rc = probe_main();
	printf("rc=%d path=%s cmd=0x%lx inner=0x%x size=%u addr=%llu\n", rc, seen_path, seen_cmd, seen_inner, seen_size, seen_addr);
	return (0);
}
EOT
if cc -std=gnu11 -Wall -Werror -DNVKMS_PROBE_HOST_TEST -o "$PH/h" "$PH/harness.c" "$KIT/nvkms_ioctl_probe.c" 2> "$PH/cc.err"; then
	probe_case() { "$PH/h" "$1" "$2" | tail -1; }
	_o=$(probe_case 3 0)
	case $_o in 'rc=0 path=/dev/nvidia-modeset cmd=0xc0106d00 inner=0xffffffff size=0 addr=0') pass "probe: the ioctl is 0xc0106d00 on /dev/nvidia-modeset with an inner command NVKMS cannot dispatch" ;; *) fail "probe call shape: $_o" ;; esac
	for _c in "3 0:reached-nvkms:0" "3 -1:reached-nvkms:0" "-2 0:open-failed:2" "3 -22:not-translated:3" "3 -25:not-translated:3" "3 -5:other-answer:4"; do
		_args=${_c%%:*}
		_rest=${_c#*:}
		_o=$("$PH/h" $_args)
		case $_o in
		*"verdict=${_rest%%:*}"*"rc=${_rest##*:} "*) pass "probe: [$_args] says verdict=${_rest%%:*} and exits ${_rest##*:}" ;;
		*) fail "probe: [$_args] want verdict=${_rest%%:*} rc=${_rest##*:}: $_o" ;;
		esac
	done
	case $(probe_case 3 -1) in rc=0*) pass "probe: EPERM from NVKMS means the ioctl reached nvidia-modeset (exit 0)" ;; *) fail "probe: EPERM was not a pass" ;; esac
	case $(probe_case -2 0) in rc=2*) pass "probe: a device that does not open exits 2" ;; *) fail "probe: an open failure was not exit 2" ;; esac
	case $(probe_case 3 -22) in rc=3*) pass "plant: EINVAL (no handler, or a size that did not translate) exits 3, not 0" ;; *) fail "probe: EINVAL was accepted" ;; esac
	case $(probe_case 3 -25) in rc=3*) pass "plant: ENOTTY exits 3, not 0" ;; *) fail "probe: ENOTTY was accepted" ;; esac
	case $(probe_case 3 -5) in rc=4*) pass "probe: any other answer exits 4" ;; *) fail "probe: EIO was not exit 4" ;; esac
	# plant: a probe that sends another command number turns the call-shape row red
	sed 's/0xc0106d00UL/0xc0106d01UL/' "$KIT/nvkms_ioctl_probe.c" > "$PH/probe_bad.c"
	cc -std=gnu11 -DNVKMS_PROBE_HOST_TEST -o "$PH/hb" "$PH/harness.c" "$PH/probe_bad.c" 2> /dev/null
	case $("$PH/hb" 3 0 | tail -1) in *cmd=0xc0106d00*) fail "plant: a probe on 0x6d01 passed the call-shape check" ;; *) pass "plant: a probe that sends another command is told apart" ;; esac
else
	fail "the NVKMS probe does not build for the host test: $(head -3 "$PH/cc.err")"
fi
# the real probe builds as a freestanding static Linux program for both architectures
for _a in aarch64 x86_64; do
	if cc --target="$_a-unknown-linux-gnu" -static -nostdlib -ffreestanding -fuse-ld=lld -O2 -o "$PH/probe-$_a" "$KIT/nvkms_ioctl_probe.c" 2> "$PH/ccl.err"; then
		pass "the NVKMS probe builds as a static Linux program for $_a"
	else
		fail "the NVKMS probe does not build for $_a: $(head -2 "$PH/ccl.err")"
	fi
done

