#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# linux_bridge_kit_test.sh, part 4 of 4: make be for real
# Sourced by linux_bridge_kit_test.sh; not a program of its own.
#

# ---- make-be.sh for real, against a fake boot environment: stub bectl, a mount point that is a plain
# directory (LB_MNT), a real minimal kernel module copied under the five staged names, a kernel file with
# an osreldate, and the stamps build-shim.sh leaves. Nothing is mounted, loaded or armed.
SYSDIR=${SYSDIR:-/usr/src/sys}
FK=$TMPD/fk
mkdir -p "$FK"
cat > "$FK/fake.c" <<'EOT'
#include <sys/param.h>
#include <sys/module.h>
#include <sys/kernel.h>
static int fake_evh(module_t m, int w, void *a) { return (0); }
static moduledata_t fake_mod = { "fake", fake_evh, NULL };
DECLARE_MODULE(fake, fake_mod, SI_SUB_DRIVERS, SI_ORDER_ANY);
MODULE_VERSION(fake, 1);
EOT
printf 'KMOD=\tfake\nSRCS=\tfake.c\nSRCS+=\tbus_if.h device_if.h\nKMODDIR?=\t/boot/modules\n.include <bsd.kmod.mk>\n' > "$FK/Makefile"
if (cd "$FK" && env -u MAKEFLAGS make SYSDIR="$SYSDIR" LD=/usr/bin/ld OBJCOPY=/usr/bin/objcopy all > "$FK/make.out" 2>&1) && [ -s "$FK/fake.ko" ] && readelf -p .comment "$FK/fake.ko" 2> /dev/null | grep -q 'Linker: LLD'; then
	MB=$TMPD/mb
	mb_setup() {	# mb_setup <name> [osreldate of the BE kernel] [stamp version]: a fresh fake tree and BE under $MB/<name>
		_d=$MB/$1
		mkdir -p "$_d/tree/firmware/gsp_ga10x" "$_d/mnt/boot/kernel" "$_d/mnt/etc" "$_d/logs"
		for _m in nvidia/nvidia.ko nvidia-modeset/nvidia-modeset.ko nvidia-linux/nvidia_linux.ko nvidia-modeset-linux/nvidia_modeset_linux.ko firmware/gsp_ga10x/nvidia_gsp_ga10x_fw.ko; do
			mkdir -p "$_d/tree/$(dirname "$_m")"
			cp "$FK/fake.ko" "$_d/tree/$_m"
		done
		for _x in nvidia nvidia-modeset nvidia-linux nvidia-modeset-linux; do printf 'sysdir /usr/src/sys\nversion %s\n' "${3:-1600030}" > "$_d/tree/$_x/.gb10-sysdir"; done
		echo "const int osreldate = ${2:-1600030};" > "$_d/k.c"
		cc -c -o "$_d/mnt/boot/kernel/kernel" "$_d/k.c"
		printf 'kernel="kernel"\n' > "$_d/mnt/boot/loader.conf"
		printf '#!/bin/sh\necho "$@" >> "%s/bectl.log"\ncase "$1" in list) printf "base\\tN\\ncloudbsd-rx7600\\tR\\n" ;; esac\nexit 0\n' "$_d" > "$_d/bectl"
		chmod +x "$_d/bectl"
	}
	mb_run() {	# mb_run <name> [make-be args...]: run the kit's make-be.sh (or $MBKIT/make-be.sh) on the fake
		_n=$1
		shift
		env GB10_WORK="$MB/$_n" BECTL="$MB/$_n/bectl" LB_MNT="$MB/$_n/mnt" LB_NO_GIT_CHECK=1 \
		    sh "${MBKIT:-$KIT}/make-be.sh" -b base -t "$MB/$_n/tree" -V abc123 -i /bin/ls -p /etc/passwd -U nobody -C /bin/sh -u "$FK/fake.ko" "$@" > "$MB/$_n/out" 2>&1
	}
	mb_setup good
	mb_run good && pass "make-be.sh builds a fake BE" || fail "make-be.sh on a fake BE failed: $(tail -3 "$MB/good/out")"
	M=$MB/good/mnt
	grep -q '^module_path="/boot/modules.nvtest;/boot/kernel;' "$M/boot/loader.conf" && pass "make-be.sh put the staged directory first in the clone's module_path" || fail "no module_path in the clone: $(tail -3 "$M/boot/loader.conf")"
	[ -s "$M/boot/modules.nvtest/linker.hints" ] && pass "kldxref ran on the staged directory" || fail "no linker.hints in the staged directory"
	[ "$(sha256 -q "$M/usr/local/sbin/testboot-return")" = "$(sed -n 's/^sha256 *= *//p' "$KIT/VENDOR")" ] && pass "the vendored testboot-return is installed, equal to the pin" || fail "testboot-return is missing or differs from the pin"
	[ "$(cat "$M/usr/local/etc/linux_bridge_testboot.version")" = abc123+unverified ] && pass "a kit that was not checked against git is recorded as +unverified (so --kit abc123 will not match)" || fail "the unchecked kit is not marked: $(cat "$M/usr/local/etc/linux_bridge_testboot.version")"
	_marker_be=nvidia-linux-bridge-test-$(date -u +%Y%m%d)-1
	[ "$(cat "$M/usr/local/etc/linux_bridge_testboot.marker")" = "$_marker_be" ] && [ "$(stat -f %Lp "$M/usr/local/etc/linux_bridge_testboot.marker")" = 444 ] && pass "G6: the fake BE marker contains its BE name and is mode 0444" || fail "G6: the fake BE marker is missing, has the wrong BE name, or is not mode 0444"
	cmp -s "$M/usr/local/etc/linux_bridge_testboot.sha256" "$MB/good/logs/linux-bridge-testboot/nvidia-linux-bridge-test-$(date -u +%Y%m%d)-1.sha256" && pass "the staged hash list is in the BE and on the host" || fail "the hash list is missing or differs between the BE and the host"
	[ "$(awk '$2 == "nvidia.ko" { print $1 }' "$M/usr/local/etc/linux_bridge_testboot.sha256")" = "$(sha256 -q "$M/boot/modules.nvtest/nvidia.ko")" ] && pass "the hash list names the staged nvidia.ko hash" || fail "the hash list does not match the staged nvidia.ko"
	grep -q 'linux_bridge_testboot_normal_be="cloudbsd-rx7600"' "$M/etc/rc.conf.d/linux_bridge_testboot" && grep -q 'linux_bridge_testboot_copyout=' "$M/etc/rc.conf.d/linux_bridge_testboot" && pass "the BE names the normal BE and the copy-out directory" || fail "rc.conf.d/linux_bridge_testboot lacks the normal BE or the copy-out"
	grep -q '^kld_list="nvidia_gsp_ga10x_fw nvidia nvidia-modeset"$' "$M/etc/rc.conf.d/kld" && pass "kld_list in the BE loads by file name" || fail "kld_list: $(cat "$M/etc/rc.conf.d/kld")"
	if [ -x "$M/usr/local/libexec/nvkms_ioctl_probe" ]; then
		brandelf "$M/usr/local/libexec/nvkms_ioctl_probe" 2> /dev/null | grep -q "brand 'Linux'" && pass "the NVKMS probe is installed as a Linux-branded program" || fail "the NVKMS probe is not Linux-branded"
	else
		fail "the NVKMS probe was not built and installed: $(grep 'probe' "$MB/good/out" | head -2)"
	fi
	grep -q 'summarize.sh --kit abc123 --hashes' "$MB/good/out" && pass "make-be.sh prints the summarize.sh command with the kit and the hash list" || fail "no summarize.sh command at the end of make-be.sh"
	# an inherited module_path that does not name the staged directory is replaced; one a later file overrides is refused
	mb_setup mp
	printf 'kernel="kernel"\nmodule_path="/boot/kernel;/boot/modules"\n' > "$MB/mp/mnt/boot/loader.conf"
	mb_run mp && grep -q 'modules.nvtest;/boot/kernel' "$MB/mp/mnt/boot/loader.conf" && pass "a module_path without the staged directory is replaced in the clone" || fail "an inherited module_path was left as it was"
	mb_setup mp2
	printf 'module_path="/boot/kernel;/boot/modules"\n' > "$MB/mp2/mnt/boot/loader.conf.local"
	mb_run mp2 && fail "plant: a loader.conf.local that overrides module_path was accepted" || { grep -q 'overrides it' "$MB/mp2/out" && pass "plant: a later loader file that overrides module_path is refused" || fail "the override refusal has no reason: $(tail -2 "$MB/mp2/out")"; }
	# the BE kernel must be the one the modules were built against
	mb_setup kv 1599999
	mb_run kv && fail "plant: a BE kernel of another __FreeBSD_version was accepted" || { grep -q 'built against 1600030' "$MB/kv/out" && pass "plant: a BE kernel that does not match the build is refused" || fail "the kernel refusal has no reason: $(tail -2 "$MB/kv/out")"; }
	grep -q '^destroy' "$MB/kv/bectl.log" && pass "a refused BE is destroyed again" || fail "the refused BE was left behind"
	mb_setup sv 1600030 1600031
	mb_run sv && fail "plant: modules built against another version than the BE kernel were accepted" || pass "plant: build stamps that differ from the BE kernel are refused"
	mb_setup nonorm
	mb_run nonorm -N no-such-be && fail "plant: a normal BE that does not exist was accepted" || { grep -q 'does not exist here' "$MB/nonorm/out" && pass "plant: a -N normal BE that does not exist is refused before the clone is made" || fail "the -N refusal has no reason: $(tail -2 "$MB/nonorm/out")"; }
	! grep -q '^create' "$MB/nonorm/bectl.log" 2> /dev/null && pass "no BE was created for the refused -N" || fail "a BE was created although -N does not exist"
	mb_setup stl
	mkdir -p "$MB/stl/outside"
	ln -s "$MB/stl/outside" "$MB/stl/mnt/boot/modules.nvtest"
	mb_run stl && fail "plant: a staged directory that is a symlink was accepted" || { [ -z "$(ls "$MB/stl/outside")" ] && pass "plant: a symlinked staged directory is refused and nothing is written behind it" || fail "modules were written behind the staged-directory link"; }
	# a loader file that is a symbolic link out of the clone is refused, and nothing is written through it
	mb_setup lnk
	echo victim > "$MB/lnk/victim"
	ln -s "$MB/lnk/victim" "$MB/lnk/mnt/boot/loader.conf.local"
	mb_run lnk && fail "plant: a loader.conf.local symlink was accepted" || { grep -q 'is a symbolic link' "$MB/lnk/out" && [ "$(cat "$MB/lnk/victim")" = victim ] && pass "plant: a symlinked loader file is refused and its target untouched" || fail "symlink refusal: $(tail -2 "$MB/lnk/out")"; }
	mb_setup lnk2
	echo victim > "$MB/lnk2/victim"
	rm -f "$MB/lnk2/mnt/boot/loader.conf"
	ln -s "$MB/lnk2/victim" "$MB/lnk2/mnt/boot/loader.conf"
	mb_run lnk2 && fail "plant: a loader.conf symlink was accepted" || { [ "$(cat "$MB/lnk2/victim")" = victim ] && pass "plant: a symlinked loader.conf is refused and its target untouched" || fail "the loader.conf symlink target was written: $(cat "$MB/lnk2/victim")"; }
	# an assignment followed by a comment counts, so a later override with a comment is seen
	mb_setup cmt
	printf 'module_path="/boot/kernel;/boot/modules" # mine
' > "$MB/cmt/mnt/boot/loader.conf.local"
	mb_run cmt && fail "plant: a module_path override with a trailing comment was accepted" || { grep -q 'overrides it' "$MB/cmt/out" && pass "plant: an override with a trailing comment is seen and refused" || fail "the commented override was not seen: $(tail -2 "$MB/cmt/out")"; }
	# the staged directory is named once in make-be.sh
	[ "$(grep -v '^[[:space:]]*#' "$KIT/make-be.sh" | grep -v 'echo' | grep -c 'modules\.nvtest')" = 1 ] && pass "make-be.sh names the staged directory once (STAGED)" || fail "make-be.sh names the staged directory in several places"
	# -V must be the commit of the kit: a scratch repository, no test hook
	GR=$TMPD/gitrepo
	mkdir -p "$GR/tests" "$GR/rc.d"
	cp -R "$KIT" "$GR/tests/linux-bridge-testboot"
	cp "$HERE/../rc.d/nvidia_linux" "$GR/rc.d/"
	git -C "$GR" init -q 2> /dev/null && git -C "$GR" add -A && _t=$(git -C "$GR" write-tree) && _c=$(GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@example.org GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@example.org git -C "$GR" commit-tree "$_t" -m kit) && git -C "$GR" update-ref HEAD "$_c"
	mb_setup vh
	env GB10_WORK="$MB/vh" BECTL="$MB/vh/bectl" LB_MNT="$MB/vh/mnt" sh "$GR/tests/linux-bridge-testboot/make-be.sh" -b base -t "$MB/vh/tree" -V deadbeef -i /bin/ls -p /etc/passwd -U nobody -C /bin/sh -u "$FK/fake.ko" > "$MB/vh/out" 2>&1 && fail "plant: -V naming another commit was accepted" || { grep -q 'is not the commit of the kit' "$MB/vh/out" && pass "plant: -V that is not the commit of the kit is refused" || fail "the -V refusal has no reason: $(tail -2 "$MB/vh/out")"; }
	echo '# edit' >> "$GR/tests/linux-bridge-testboot/summarize.sh"
	HEADSHA=$(git -C "$GR" rev-parse HEAD)
	mb_setup vd
	env GB10_WORK="$MB/vd" BECTL="$MB/vd/bectl" LB_MNT="$MB/vd/mnt" sh "$GR/tests/linux-bridge-testboot/make-be.sh" -b base -t "$MB/vd/tree" -V "$HEADSHA" -i /bin/ls -p /etc/passwd -U nobody -C /bin/sh -u "$FK/fake.ko" > "$MB/vd/out" 2>&1 && fail "plant: a kit with uncommitted changes was accepted" || { grep -q 'uncommitted changes' "$MB/vd/out" && pass "plant: a kit with uncommitted changes is refused" || fail "the dirty-kit refusal has no reason: $(tail -2 "$MB/vd/out")"; }
	# the vendored testboot-return must equal its pin
	MBKIT=$TMPD/kit-copy
	mkdir -p "$MBKIT" "$TMPD/rc.d"
	cp "$KIT"/* "$MBKIT/"
	cp "$HERE/../rc.d/nvidia_linux" "$TMPD/rc.d/"
	mkdir -p "$TMPD/tests"
	rm -rf "$TMPD/tests/linux-bridge-testboot"
	mv "$MBKIT" "$TMPD/tests/linux-bridge-testboot"
	MBKIT=$TMPD/tests/linux-bridge-testboot
	echo '# tampered' >> "$MBKIT/testboot-return"
	mb_setup pin
	mb_run pin && fail "plant: a testboot-return that differs from the pin was accepted" || { grep -q 'VENDOR pins' "$MB/pin/out" && pass "plant: a testboot-return that differs from the VENDOR pin is refused" || fail "the pin refusal has no reason: $(tail -2 "$MB/pin/out")"; }
	MBKIT=
else
	fail "cannot build the fake kernel module for the make-be.sh tests: $(tail -3 "$FK/make.out")"
fi

# G2: M1's intentional hit was consumed by its control above; no ordinary test
# path may leave another PATH-sentinel hit.
if [ -s "$SENT/hits" ]; then
	fail "G2: a host test reached the PATH shutdown sentinel: $(cat "$SENT/hits")"
else
	pass "G2: no host test path reached the PATH shutdown sentinel"
fi
[ "$fails" -eq 0 ] || { echo "linux_bridge_kit_test: $fails FAILED" >&2; exit 1; }
echo "linux_bridge_kit_test: all passed"
