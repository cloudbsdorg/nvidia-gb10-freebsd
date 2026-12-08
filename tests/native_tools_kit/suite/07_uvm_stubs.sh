#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_tools_kit_test.sh, part 7 of 8: uvm stubs
# Sourced by native_tools_kit_test.sh; not a program of its own.
#

	_u=$(guard_uvm_stage "$UVMT"); _us=$?
	[ "$_us" = 0 ] && [ "$(printf '%s\n' "$_u" | grep -c .)" = 4 ] && ok "guard_uvm_stage: the module and the three programs, each equal to its hash, pass and are listed" || no "guard_uvm_stage: the good directory gave $_us: $_u"
	cp -R "$UVMT" "$T/uvm-bad1"; printf 'x' >> "$T/uvm-bad1/uvm_owner_race"
	_u=$(guard_uvm_stage "$T/uvm-bad1"); _us=$?
	[ "$_us" = 1 ] && printf '%s' "$_u" | grep -q 'uvm_owner_race differs from the list' && ok "guard_uvm_stage: a program that differs from its hash fails and is named" || no "guard_uvm_stage: the changed program gave $_us: $_u"
	cp -R "$UVMT" "$T/uvm-bad2"; rm "$T/uvm-bad2/uvm_owner_probe"
	_u=$(guard_uvm_stage "$T/uvm-bad2"); _us=$?
	[ "$_us" = 1 ] && printf '%s' "$_u" | grep -q 'missing .*uvm_owner_probe' && ok "guard_uvm_stage: a listed program that is missing fails" || no "guard_uvm_stage: the missing program gave $_us: $_u"
	cp -R "$UVMT" "$T/uvm-bad3"; grep -v 'nvidia-uvm.ko' "$T/uvm-bad3/SHA256.txt" > "$T/uvm-bad3/x"; mv "$T/uvm-bad3/x" "$T/uvm-bad3/SHA256.txt"
	_u=$(guard_uvm_stage "$T/uvm-bad3"); _us=$?
	[ "$_us" = 1 ] && printf '%s' "$_u" | grep -q 'does not list nvidia-uvm.ko' && ok "guard_uvm_stage: a list without the module fails" || no "guard_uvm_stage: the short list gave $_us: $_u"

	# make-be.sh: a native module with its programs is staged (and has no static rows); the refusals
	_UB=$T/uvm-be; _UBK=$T/native-uvm.ko; cp "$STAGE/nvidia.ko" "$_UBK"
	mkclone "$T/clone-uvm/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -u "$_UBK" -t "$UVMT" -D 20990110 > "$T/mb-uvm.out" 2>&1
	expect_msg 0 $? "make-be.sh: a native nvidia-uvm.ko with its test programs is accepted" "$(tail -3 "$T/mb-uvm.out")"
	_R2=$T/clone-uvm/root; _M2=$_R2/boot/modules.nvnative-test/uvm
	for _uf in nvidia-uvm.ko uvm_ioctl_test uvm_owner_probe uvm_owner_race SHA256.txt; do
		[ -f "$_M2/$_uf" ] && ok "make-be.sh: uvm/$_uf is installed" || no "make-be.sh: uvm/$_uf is not installed"
	done
	cmp -s "$_UBK" "$_M2/nvidia-uvm.ko" && ok "make-be.sh: the installed nvidia-uvm.ko is the one given with -u" || no "make-be.sh: uvm/nvidia-uvm.ko differs from -u"
	for _r in uvm-ioctl-suite uvm-owner-probe uvm-owner-race; do
		[ ! -e "$_R2/usr/local/share/nvidia-native-tools-test/static-rows/$_r" ] && ok "make-be.sh: a native module leaves no static row for $_r (the boot runs it)" || no "make-be.sh: a static row for $_r exists although the module is native"
	done
	[ -f "$_R2/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" ] && ok "make-be.sh: the PRIME row stays a static row" || no "make-be.sh: no static row for prime-import"
	grep -q '^uvm rows: ' "$T/mb-uvm.out" && ok "make-be.sh says that the uvm rows run at boot" || no "make-be.sh does not say that the uvm rows run at boot"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_R2" -U -s "$SHAFILE" > "$T/cb-uvm.out" 2>&1
	_cbf=$(grep '^FAIL' "$T/cb-uvm.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf" ] && ok "check-be.sh: a clone with a native uvm/ passes every check but the commit comparison" || no "check-be.sh on the clone with uvm/: $_cbf"
	grep -q '^ok   uvm/ holds the module, the three programs and the list' "$T/cb-uvm.out" && grep -q '^ok   row uvm-owner-race runs at boot' "$T/cb-uvm.out" && ok "check-be.sh: uvm/ and the missing static rows are checked" || no "check-be.sh did not check uvm/: $(grep uvm "$T/cb-uvm.out" | head -3)"
	# a Linux-dependent module in uvm/ is a FAIL; so is a changed program, an extra file, a symbolic link
	mkdir -p "$T/uvm-stubs-linux"
	cat > "$T/uvm-stubs-linux/kldxref" <<'EOF'
#!/bin/sh
for _d do :; done
for _k in "$_d"/*; do
	_n=${_k##*/}; printf '  module %s\n    depends on kernel.\n' "${_n%.ko}"
	case $_n in nvidia-uvm.ko) printf '    depends on linux64elf.\n' ;; esac
done
EOF
	chmod 0755 "$T/uvm-stubs-linux/kldxref"
	env NVNT_TEST_PATH="$T/uvm-stubs-linux" TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_R2" -U -s "$SHAFILE" > "$T/cb-uvm-linux.out" 2>&1
	grep -q '^FAIL uvm/nvidia-uvm.ko depends on .*linux64elf' "$T/cb-uvm-linux.out" && ok "check-be.sh: a Linux-dependent nvidia-uvm.ko in uvm/ is a FAIL" || no "check-be.sh did not FAIL on a Linux-dependent nvidia-uvm.ko: $(grep -i 'uvm' "$T/cb-uvm-linux.out" | head -3)"
	chmod u+w "$_M2" "$_M2"/*; printf 'x' >> "$_M2/uvm_owner_race"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_R2" -U -s "$SHAFILE" > "$T/cb-uvm-hash.out" 2>&1
	grep -q '^FAIL uvm/: .*uvm_owner_race differs from the list' "$T/cb-uvm-hash.out" && ok "check-be.sh: a changed uvm program is a FAIL" || no "check-be.sh did not FAIL on a changed uvm program"
	cp "$UVMT/uvm_owner_race" "$_M2/uvm_owner_race"; : > "$_M2/extra"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_R2" -U -s "$SHAFILE" > "$T/cb-uvm-extra.out" 2>&1
	grep -q '^FAIL uvm/ does not hold exactly' "$T/cb-uvm-extra.out" && ok "check-be.sh: an extra file in uvm/ is a FAIL" || no "check-be.sh did not FAIL on an extra file in uvm/"
	rm -f "$_M2/extra"

	# make-be.sh refusals: a native module without its programs, programs without a native module, a Linux module
	# with programs, a program that differs from its hash, a program that is missing
	mkclone "$T/clone-uvm2/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm2/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -u "$_UBK" -D 20990111 > "$T/mb-uvm2.out" 2>&1
	expect 1 $? "make-be.sh refuses a native nvidia-uvm.ko without -t"
	grep -q 'need the uvm-bsd test programs' "$T/mb-uvm2.out" && ok "make-be.sh: the refusal of a native module without -t says what is missing" || no "make-be.sh: the refusal text is $(cat "$T/mb-uvm2.out" | tail -2)"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm2/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -t "$UVMT" -D 20990111 > "$T/mb-uvm3.out" 2>&1
	expect 2 $? "make-be.sh refuses -t without -u"
	[ -f "$T/synthetic-uvm.ko" ] || no "the Linux-dependent control module of the earlier test is missing"
	mkclone "$T/clone-uvm3/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm3/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 NVNT_TEST_PATH="$T/classify-stub" GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -u "$T/synthetic-uvm.ko" -t "$UVMT" -D 20990112 > "$T/mb-uvm4.out" 2>&1
	expect 1 $? "make-be.sh refuses -t with a Linux-dependent nvidia-uvm.ko (it is never installed)"
	grep -q 'needs-linux' "$T/mb-uvm4.out" && ok "make-be.sh: the refusal names the status needs-linux" || no "make-be.sh: refusal text is $(tail -2 "$T/mb-uvm4.out")"
	grep -q 'drop -t' "$T/mb-uvm4.out" && ok "make-be.sh: the -t refusal says to drop -t or pass a native module" || no "make-be.sh: the -t refusal does not say what to do: $(tail -2 "$T/mb-uvm4.out")"
	mkclone "$T/clone-uvm5/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm5/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -d "$_UBK" -D 20990114 > "$T/mb-uvm7.out" 2>&1
	[ "$(head -1 "$T/clone-uvm5/root/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" 2> /dev/null)" = not-available ] && grep -q 'no PRIME row' "$T/clone-uvm5/root/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" && ok "make-be.sh: a native -d module gives the PRIME row not-available (never the status native)" || no "make-be.sh: the PRIME row of a native -d module is $(head -1 "$T/clone-uvm5/root/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" 2> /dev/null)"
	cp -R "$UVMT" "$T/uvm-bad4"; printf 'x' >> "$T/uvm-bad4/uvm_ioctl_test"
	mkclone "$T/clone-uvm4/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm4/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -u "$_UBK" -t "$T/uvm-bad4" -D 20990113 > "$T/mb-uvm5.out" 2>&1
	expect 1 $? "make-be.sh refuses a uvm test program that differs from its hash"
	cp -R "$UVMT" "$T/uvm-bad5"; rm "$T/uvm-bad5/uvm_owner_probe"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-uvm4/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -m "$STAGE" -u "$_UBK" -t "$T/uvm-bad5" -D 20990113 > "$T/mb-uvm6.out" 2>&1
	expect 1 $? "make-be.sh refuses a missing uvm test program"
	grep -q 'uvm_owner_probe is missing' "$T/mb-uvm6.out" && ok "make-be.sh: the missing program is named" || no "make-be.sh: refusal text is $(tail -2 "$T/mb-uvm6.out")"

	# the one-shot with uvm/ staged, run in the foreground with stubbed system commands
	mkdir -p "$T/uvm-stubs"
	cat > "$T/uvm-stubs/kldunload" <<EOF
#!/bin/sh
echo "\$*" >> "$T/kldunload.log"
grep -vx "\$1" "$T/loaded" > "$T/loaded.new"; mv "$T/loaded.new" "$T/loaded"
EOF
	cat > "$T/uvm-stubs/chroot" <<'EOF'
#!/bin/sh
# the stand-in of chroot(8) -u nobody -g GID / prog: the host test is not root, so it runs the program as it is
echo "$*" >> "$CHROOT_ARGS"
while [ "$#" -gt 0 ]; do case $1 in -u | -g) shift 2 ;; /) shift; break ;; *) break ;; esac; done
exec "$@"
EOF
	# kldstat as the kernel prints it: the file and, below it, the module record of the same module
	cat > "$T/uvm-stubs/kldstat" <<EOF
#!/bin/sh
if [ "\$*" = "-v" ]; then
	"$S/kldstat" -v
	if grep -qx nvidia-uvm "$T/loaded"; then echo "                1 nvidia_uvm"; fi
	exit 0
fi
exec "$S/kldstat" "\$@"
EOF
	# stat(1) for the RM node: the group of the fake node is FAKE_NODE_GROUP ("gid,name", default 44,video), whatever /dev/null has
	cat > "$T/uvm-stubs/stat" <<'EOF'
#!/bin/sh
for _a do :; done
case $_a in */nvidiactl) [ -e "$_a" ] && { echo "${FAKE_NODE_GROUP:-44,video}" | tr , ' '; exit 0; } ;; esac
exec /usr/bin/stat "$@"
EOF
	cat > "$T/uvm-stubs/timeout" <<'TMEOF'
#!/bin/sh
# records what reaches timeout(1) (the real one runs): the test reads the deadline each program was given
echo "$*" >> "$TIMEOUT_LOG"
exec /usr/bin/timeout "$@"
TMEOF
	TIMEOUT_LOG=$T/timeout.log; export TIMEOUT_LOG
	CHROOT_ARGS=$T/chroot.args; export CHROOT_ARGS
	chmod 0755 "$T/uvm-stubs/kldunload" "$T/uvm-stubs/chroot" "$T/uvm-stubs/kldstat" "$T/uvm-stubs/stat" "$T/uvm-stubs/timeout"
	uvmrun() {	# uvmrun <name> <FAKE_UVM mode or -> <mods dir> [extra rc variables]: one run; sets URUN to the run directory
		: > "$T/loaded"; : > "$T/kldunload.log"; : > "$T/chroot.args"; : > "$T/timeout.log"; rm -f "$T/returned"
		ln -sf /dev/null "$T/dev/nvidia-uvm"
		RC_EXTRA="FAKE_UVM=${2:--} nvidia_native_tools_testboot_mods=$3 ${4:-}"
		RC_OWNER=kitowner
		URUN=$(rcrun "$T/work-$1" "$T/copyout-$1" "$T/return" "${5:-$T/uvm-stubs}")
		RC_EXTRA=
		reap_stub_children
	}
	ust() { /usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print([r["status"] for r in d["rows"] if r["name"]==sys.argv[2]][0])' "$URUN/summary.json" "$1" 2> /dev/null; }
	_UM=$T/mods-uvm; rm -rf "$_UM"; cp -R "$T/mods" "$_UM"; mkdir "$_UM/uvm"; cp "$UVMT"/nvidia-uvm.ko "$UVMT"/uvm_ioctl_test "$UVMT"/uvm_owner_probe "$UVMT"/uvm_owner_race "$UVMT"/SHA256.txt "$_UM/uvm/"
	uvmrun good - "$_UM"
	if [ -z "$URUN" ]; then no "the uvm one-shot made no run directory: $(cat "$T/work-good.out")"; else
		for _p in uvm-node-group:pass ko-native-nvidia-uvm:pass load-nvidia-uvm:pass uvm-node:pass env-uvm-loaded:pass env-uvm-delta:pass uvm-ioctl-suite:pass uvm-owner-probe:pass uvm-owner-race:pass uvm-leftovers:pass uvm-unload:pass env-uvm-unloaded-delta:pass env-after-delta:pass done:info; do
			_r=${_p%%:*}; _w=${_p#*:}; _g=$(ust "$_r")
			[ "$_g" = "$_w" ] && ok "uvm one-shot: row $_r is $_w" || no "uvm one-shot: row $_r is '${_g:-missing}', wanted $_w ($(grep "\"row\":\"$_r\"" "$URUN/results.jsonl" | tail -1 | cut -c1-240))"
		done
		_ln() { grep -n "\"row\":\"$1\"" "$URUN/results.jsonl" | head -1 | cut -d: -f1; }
		[ "$(_ln load-nvidia-modeset)" -lt "$(_ln load-nvidia-uvm)" ] && [ "$(_ln load-nvidia-uvm)" -lt "$(_ln uvm-ioctl-suite)" ] && [ "$(_ln uvm-owner-race)" -lt "$(_ln uvm-unload)" ] && ok "uvm one-shot: nvidia-uvm.ko is loaded after nvidia-modeset.ko, the rows run, then it is unloaded" || no "uvm one-shot: the order of the load, the rows and the unload is wrong"
		_ng=44
		grep -q -- "-u nobody -g $_ng /" "$T/chroot.args" && grep -q -- "-g $_ng " "$URUN/uvm-owner-probe.out" && grep -q -- "-g $_ng " "$URUN/uvm-owner-race.out" && ok "uvm one-shot: the ioctl suite, the probe and the race loops are given the group of the RM nodes ($_ng), read from the node" || no "uvm one-shot: the node group $_ng is not passed: chroot '$(cat "$T/chroot.args")', probe '$(head -1 "$URUN/uvm-owner-probe.out")'"
		grep -q 'nvidia_uvm' "$URUN/env-uvm-loaded.kldstat" && ok "uvm one-shot: the listing holds the file and the module record of nvidia-uvm (the delta compares them as one module)" || no "uvm one-shot: the kldstat stub printed no module record"
		[ "$(cat "$T/kldunload.log")" = "nvidia-uvm" ] && ok "uvm one-shot: the only module unloaded is nvidia-uvm" || no "uvm one-shot: kldunload calls: $(cat "$T/kldunload.log")"
		grep -q 'nvidia-uvm' "$T/loaded" && no "uvm one-shot: nvidia-uvm is still loaded at the end" || ok "uvm one-shot: nvidia-uvm is not loaded at the end"
		[ -f "$URUN/uvm-ioctl-suite.execs" ] && [ -f "$URUN/uvm-owner-probe.execs" ] && grep -q '/uvm/uvm_ioctl_test is a FreeBSD-branded ELF' "$URUN/uvm-ioctl-suite.execs" && ok "uvm one-shot: the ioctl suite and the probe are traced (the exec check saw the program)" || no "uvm one-shot: no exec record of the ioctl suite"
		grep -q '"row":"uvm-ioctl-suite","status":"pass"' "$URUN/results.jsonl" && [ ! -e "$T/kitroot/static-rows/uvm-ioctl-suite.used" ] && ok "uvm one-shot: the uvm rows come from the run, not from a static row" || no "uvm one-shot: static row used"
	fi
	# a failing program fails its row only; the module is still unloaded
	for _c in "ioctl-fail:uvm-ioctl-suite:1 check(s) failed" "probe-nopos:uvm-owner-probe:no positive owner row" "probe-notok:uvm-owner-probe:not ok" "race-vacuous:uvm-owner-race:loop 3 did too little"; do
		_m=${_c%%:*}; _rest=${_c#*:}; _r=${_rest%%:*}; _pat=${_rest#*:}
		uvmrun "f-$_m" "$_m" "$_UM"
		_g=$(ust "$_r"); _d=$(rowf "$URUN/summary.json" "$_r" detail)
		[ "$_g" = fail ] && printf '%s' "$_d" | grep -q "$_pat" && ok "uvm one-shot: $_m fails row $_r with its reason" || no "uvm one-shot: $_m gave $_r '$_g': $_d"
		[ "$(ust uvm-unload)" = pass ] && [ "$(ust done)" = info ] && ok "uvm one-shot: after $_m the module is unloaded and the run completes" || no "uvm one-shot: after $_m the run did not unload or complete"
	done
	# the group of the RM nodes cannot be read (no nvidiactl): the rows are not run, the module is not loaded
	rm -rf "$T/dev-nogrp"; mkdir -p "$T/dev-nogrp"; ln -s /dev/null "$T/dev-nogrp/nvidia1"; ln -s /dev/null "$T/dev-nogrp/nvidia-modeset"; ln -s /dev/null "$T/dev-nogrp/nvidia-uvm"
	uvmrun nogrp - "$_UM" "nvidia_native_tools_testboot_devdir=$T/dev-nogrp"
	[ "$(ust uvm-node-group)" = fail ] && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && ok "uvm one-shot: an unreadable node group fails uvm-node-group and runs no uvm row" || no "uvm one-shot: no node group: '$(ust uvm-node-group)' ioctl '$(ust uvm-ioctl-suite)'"
	# the group of the RM nodes is refused when it is gid 0 / wheel (the privileged groups), and when it is not one the
	# administrator expects; nothing is loaded and no uvm row runs; a group in the expected set is accepted
	for _c in "0,wheel:privileged" "5,operator:privileged" "9,kmem:privileged" "200,gpu:not in the expected set"; do
		_gv=${_c%%:*}; _gp=${_c#*:}
		uvmrun "grp-${_gv%%,*}" "-" "$_UM" "FAKE_NODE_GROUP=$_gv"
		_d=$(rowf "$URUN/summary.json" uvm-node-group detail)
		[ "$(ust uvm-node-group)" = fail ] && printf '%s' "$_d" | grep -q "$_gp" && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && [ ! -s "$T/chroot.args" ] && ok "uvm one-shot: the node group '$_gv' fails closed ($_gp): no uvm row runs, nothing is loaded" || no "uvm one-shot: the node group '$_gv': '$(ust uvm-node-group)' $_d, ioctl '$(ust uvm-ioctl-suite)'"
	done
	uvmrun grp2 - "$_UM" "FAKE_NODE_GROUP=200,gpu nvidia_native_tools_testboot_node_groups=video,gpu"
	[ "$(ust uvm-node-group)" = pass ] && [ "$(ust uvm-ioctl-suite)" = pass ] && ok "uvm one-shot: a group named in nvidia_native_tools_testboot_node_groups is accepted" || no "uvm one-shot: the expected group 'gpu' gave '$(ust uvm-node-group)' / ioctl '$(ust uvm-ioctl-suite)'"
	uvmrun grp3 - "$_UM" "FAKE_NODE_GROUP=200,gpu nvidia_native_tools_testboot_node_groups=video,200"
	[ "$(ust uvm-node-group)" = pass ] && ok "uvm one-shot: an expected group can be named by its number" || no "uvm one-shot: the group given by number gave '$(ust uvm-node-group)'"
	# a group number with a leading zero is refused before it is used: "00" is gid 0 (the privileged group) written in
	# another way, and the rule that refuses gid 0 compares the number as it is, so it would not see it.  The row says
	# what the number is (the privileged group) and where the administrator changes it (hw.nvidia.gpu_gid), and it does
	# not call the group an unknown value: it is known, it is just written in a way the kit cannot use.  The group is
	# read, so the node exists; nothing is loaded and no uvm row runs, and the run goes on to the return.
	uvmrun grp-lz - "$_UM" "FAKE_NODE_GROUP=00,gpu nvidia_native_tools_testboot_node_groups=video,gpu"
	_d=$(rowf "$URUN/summary.json" uvm-node-group detail)
	[ "$(ust uvm-node-group)" = fail ] && printf '%s' "$_d" | grep -q 'privileged' && printf '%s' "$_d" | grep -q 'hw.nvidia.gpu_gid' && ! printf '%s' "$_d" | grep -q 'unknown value' && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && [ ! -s "$T/chroot.args" ] && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: a node group with a leading zero ('00') is refused: the row names the privileged group and hw.nvidia.gpu_gid, no uvm row runs, nothing is loaded, no test user is given the group, and the run ends with the return" || no "uvm one-shot: the node group '00,gpu': '$(ust uvm-node-group)' $_d, ioctl '$(ust uvm-ioctl-suite)', done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)', loaded $(cat "$T/loaded")"
	# a group that is not a number at all is refused the same way
	uvmrun grp-nan - "$_UM" "FAKE_NODE_GROUP=gpu,video nvidia_native_tools_testboot_node_groups=video"
	_d=$(rowf "$URUN/summary.json" uvm-node-group detail)
	[ "$(ust uvm-node-group)" = fail ] && printf '%s' "$_d" | grep -q 'is not a number' && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && [ ! -s "$T/chroot.args" ] && ok "uvm one-shot: a node group that is not a number ('gpu') is refused: no uvm row runs, nothing is loaded" || no "uvm one-shot: the node group 'gpu,video': '$(ust uvm-node-group)' $_d, ioctl '$(ust uvm-ioctl-suite)', loaded $(cat "$T/loaded")"
	# a privileged group is refused by its own rule even when the administrator names it in _node_groups: the allow-list
	# would accept it, so this is the case where the privileged rule is the only guard
	for _c in "0,wheel:video,wheel" "5,operator:video,operator" "2,kmem:video,kmem" "3,sys:video,3" "4,tty:tty"; do
		_gv=${_c%%:*}; _gl=${_c#*:}
		uvmrun "grpp-${_gv%%,*}" "-" "$_UM" "FAKE_NODE_GROUP=$_gv nvidia_native_tools_testboot_node_groups=$_gl"
		_d=$(rowf "$URUN/summary.json" uvm-node-group detail)
		[ "$(ust uvm-node-group)" = fail ] && printf '%s' "$_d" | grep -q 'privileged group' && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && [ ! -s "$T/chroot.args" ] && ok "uvm one-shot: the privileged group '$_gv' is refused although _node_groups names it ($_gl): nothing is loaded, no uvm row runs" || no "uvm one-shot: the privileged group '$_gv' with _node_groups=$_gl: '$(ust uvm-node-group)' $_d, ioctl '$(ust uvm-ioctl-suite)', loaded $(cat "$T/loaded")"
	done
	# a value that is not a number in the deadline arithmetic fails the race row (a bad race duration: that row only; a bad
	# probe deadline: every row that would run a program, see the pt loop above): the shell survives, the run ends, the
	# return to the safe boot environment is called.  A value that is not a number, a value that is out of range and a
	# value with a leading zero are three faults, and the row says which one it is.  A value that is not a number at all
	# is not a number with a leading zero: "08x" stays invalid when the zero is taken away, so the row must not tell
	# the operator to write it without one.
	for _c in "nvidia_native_tools_testboot_uvm_race_seconds=20s" "nvidia_native_tools_testboot_probe_timeout=abc" "nvidia_native_tools_testboot_uvm_race_seconds=" \
	    "nvidia_native_tools_testboot_uvm_race_seconds=08x" "nvidia_native_tools_testboot_probe_timeout=08s"; do
		uvmrun "num-$(printf %s "$_c" | tr -c 'A-Za-z0-9' _)" - "$_UM" "$_c"
		_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
		[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'is not a number' && ! printf '%s' "$_d" | grep -q 'has a leading zero' && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: $_c fails the race row only; the run ends and the return is called" || no "uvm one-shot: $_c: race '$(ust uvm-owner-race)' $_d, done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)'"
		[ "$(ust uvm-unload)" = pass ] && ok "uvm one-shot: with $_c the module is still unloaded" || no "uvm one-shot: with $_c the unload is '$(ust uvm-unload)'"
	done
	for _c in "nvidia_native_tools_testboot_uvm_race_seconds=0" "nvidia_native_tools_testboot_uvm_race_seconds=99999999" "nvidia_native_tools_testboot_probe_timeout=0"; do
		uvmrun "num-$(printf %s "$_c" | tr -c 'A-Za-z0-9' _)" - "$_UM" "$_c"
		_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
		[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'is out of range' && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: $_c fails the race row only; the run ends and the return is called" || no "uvm one-shot: $_c: race '$(ust uvm-owner-race)' $_d, done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)'"
		[ "$(ust uvm-unload)" = pass ] && ok "uvm one-shot: with $_c the module is still unloaded" || no "uvm one-shot: with $_c the unload is '$(ust uvm-unload)'"
	done
	# a value with more digits than the range has is out of range, and it is refused before the shell's integer
	# comparison sees it: that comparison answers "out of range" on the terminal and writes a diagnostic, and the
	# check is there to keep the return path whole.  The row says out of range and the run goes on to the return.
	uvmrun num-big - "$_UM" "nvidia_native_tools_testboot_uvm_race_seconds=99999999999999999999"
	_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
	[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'is out of range' && [ -s "$URUN/rc.log" ] && ! grep -q ': out of range' "$URUN/rc.log" && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: a 20-digit race value fails the race row as out of range, without an integer diagnostic, and the return is called" || no "uvm one-shot: a 20-digit race value: race '$(ust uvm-owner-race)' $_d, done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)', the run said: $(grep ': out of range' "$T/work-num-big.out" 2> /dev/null | head -1)"
	[ "$(ust uvm-unload)" = pass ] && ok "uvm one-shot: with a 20-digit race value the module is still unloaded" || no "uvm one-shot: with a 20-digit race value the unload is '$(ust uvm-unload)'"
	# a number with a leading zero is refused by the same check, and it must be: the shell's arithmetic reads "08" as an
	# octal constant, "08" is not a valid one, and the arithmetic then ends the shell (and with it the return to the
	# safe boot environment); "010" is a valid octal constant but the wrong number (10 written as octal is 8).  The row
	# fails, the run ends, the return is called: the shell is not ended.  The row says the value has a leading zero and
	# does not call it out of range: "010" is a number and it is in range.  "00" is refused as well: it is a leading
	# zero, and the zero itself is not a number of seconds.
	for _c in "nvidia_native_tools_testboot_uvm_race_seconds=08" "nvidia_native_tools_testboot_uvm_race_seconds=09" "nvidia_native_tools_testboot_uvm_race_seconds=010" \
	    "nvidia_native_tools_testboot_uvm_race_seconds=00" "nvidia_native_tools_testboot_probe_timeout=08" "nvidia_native_tools_testboot_probe_timeout=09" \
	    "nvidia_native_tools_testboot_probe_timeout=010" "nvidia_native_tools_testboot_probe_timeout=00"; do
		uvmrun "lz-$(printf %s "$_c" | tr -c 'A-Za-z0-9' _)" - "$_UM" "$_c"
		_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
		[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'has a leading zero: write it without a leading zero' && ! printf '%s' "$_d" | grep -q 'is out of range' && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: $_c fails the race row only; the run ends and the return is called" || no "uvm one-shot: $_c: race '$(ust uvm-owner-race)' $_d, done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)', summary $([ -f "$URUN/summary.json" ] && echo present || echo missing)"
		[ "$(ust uvm-unload)" = pass ] && ok "uvm one-shot: with $_c the module is still unloaded" || no "uvm one-shot: with $_c the unload is '$(ust uvm-unload)'"
	done
	# the deadline (_probe_timeout) is validated ONCE and every program runs under the validated value only.  timeout(1)
	# reads 0, 00, 0s, 0.0 and nan as "no limit", so a hanging program would hold the run, and the return to the safe boot
	# environment, for ever.  For each of these values, and for -1, an empty value and a value above the bound, all three
	# uvm rows fail and say the program is not started (the stand-in programs and chroot leave no trace: they never ran),
	# the unload still runs under the default, the run ends, and the return is called.  The control is the same run with
	# a good value, which starts every program (below, "num-ok").
	uvmrun num-ok - "$_UM" "nvidia_native_tools_testboot_probe_timeout=30"
	[ "$(ust uvm-ioctl-suite)" = pass ] && [ "$(ust uvm-owner-probe)" = pass ] && [ "$(ust uvm-owner-race)" = pass ] && [ -s "$T/chroot.args" ] && [ -e "$URUN/uvm-owner-probe.out" ] && grep -q -- '^-k 5 30 chroot .*uvm_ioctl_test' "$T/timeout.log" && grep -q -- '^-k 5 30 .*uvm_owner_probe' "$T/timeout.log" && grep -q -- '^-k 5 130 .*uvm_owner_race' "$T/timeout.log" && grep -q -- '^-k 5 30 kldunload nvidia-uvm$' "$T/timeout.log" && ! grep -q "FAIL BOOT_PROBE_TIMEOUT" "$URUN/nvrm-info/results.txt" && ok "uvm one-shot: with a good deadline (30) the three programs are started and pass, under timeout -k 5 30 (the race 5 x 20 + 30 = 130, the unload 30; control of the deadline tests)" || no "uvm one-shot: the control with a deadline of 30: ioctl '$(ust uvm-ioctl-suite)', probe '$(ust uvm-owner-probe)', race '$(ust uvm-owner-race)'"
	_ptn=0
	for _v in 0 00 0s 0.0 nan -1 '' 86401 9223372036854775808 18446744073709551617; do
		_ptn=$((_ptn + 1))
		uvmrun "pt$_ptn" - "$_UM" "nvidia_native_tools_testboot_probe_timeout=$_v"
		_bad=
		case $_v in 00) _pp='has a leading zero' ;; 0 | 86401 | 9223372036854775808 | 18446744073709551617) _pp='is out of range' ;; *) _pp='is not a number' ;; esac
		for _r in uvm-ioctl-suite uvm-owner-probe uvm-owner-race; do
			_d=$(rowf "$URUN/summary.json" "$_r" detail)
			[ "$(ust "$_r")" = fail ] && printf '%s' "$_d" | grep -qE "$_pp.*the program is not started" && [ ! -e "$URUN/$_r.out" ] || _bad="$_bad $_r('$(ust "$_r")': $_d)"
		done
		[ -z "$_bad" ] && [ ! -s "$T/chroot.args" ] && ok "uvm one-shot: a deadline of '$_v' fails the three uvm rows and none of the programs is started" || no "uvm one-shot: a deadline of '$_v':$_bad chroot '$(cat "$T/chroot.args")'"
		[ -z "$(grep -v 'kldunload nvidia-uvm$' "$T/timeout.log")" ] && grep -q "FAIL BOOT_PROBE_TIMEOUT='invalid' is not a number" "$URUN/nvrm-info/results.txt" && [ "$(ust nvrm-info)" = fail ] && grep -q "^== .*nvidia_native_tools_testboot_probe_timeout" "$URUN/rc.log" && ok "uvm one-shot: with a deadline of '$_v' timeout(1) is called for nothing but the unload, and the nvrm-info probes are refused by their own check" || no "uvm one-shot: with a deadline of '$_v' timeout(1) was called with: $(grep -v 'kldunload nvidia-uvm$' "$T/timeout.log" | head -3 | tr '\n' ';'); nvrm-info: $(grep BOOT_PROBE_TIMEOUT "$URUN/nvrm-info/results.txt" | head -1)"
		[ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: with a deadline of '$_v' the run ends and the return is called" || no "uvm one-shot: with a deadline of '$_v': done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)'"
		[ "$(ust uvm-unload)" = pass ] && [ "$(cat "$T/kldunload.log")" = nvidia-uvm ] && grep -q -- '^-k 5 120 kldunload nvidia-uvm$' "$T/timeout.log" && rowf "$URUN/summary.json" uvm-unload detail | grep -q 'the default 120 s' && ok "uvm one-shot: with a deadline of '$_v' the module is still unloaded, under the default deadline (timeout -k 5 120)" || no "uvm one-shot: with a deadline of '$_v' the unload is '$(ust uvm-unload)'"
	done
	# the case the value is for: a program that never returns, with a deadline of no limit, must not hold the run
	uvmrun pt-hang ioctl-hang "$_UM" "nvidia_native_tools_testboot_probe_timeout=0"
	_d=$(rowf "$URUN/summary.json" uvm-ioctl-suite detail)
	[ "$(ust uvm-ioctl-suite)" = fail ] && printf '%s' "$_d" | grep -q 'the program is not started' && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: a hanging ioctl suite with a deadline of 0 is not started, and the run reaches the return" || no "uvm one-shot: the hanging ioctl suite with a deadline of 0: '$(ust uvm-ioctl-suite)' $_d, done '$(ust done)'"
	# an unload that never returns is stopped at its own deadline: a failed row, then the run goes on to the return
	rm -rf "$T/uvm-stubs-hang"; cp -R "$T/uvm-stubs" "$T/uvm-stubs-hang"
	printf '#!/bin/sh\nexec sleep 60\n' > "$T/uvm-stubs-hang/kldunload"; chmod 0755 "$T/uvm-stubs-hang/kldunload"
	uvmrun unl - "$_UM" "nvidia_native_tools_testboot_probe_timeout=2" "$T/uvm-stubs-hang"
	_d=$(rowf "$URUN/summary.json" uvm-unload detail)
	[ "$(ust uvm-unload)" = fail ] && printf '%s' "$_d" | grep -q 'stopped after 2 s' && [ "$(ust done)" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "uvm one-shot: a hanging unload is stopped at its deadline, recorded as a fail, and the run goes on to the return" || no "uvm one-shot: the hanging unload: '$(ust uvm-unload)' $_d, done '$(ust done)', returned '$(cat "$T/returned" 2> /dev/null)'"
	# a program that hangs is stopped at its deadline and its row says so
	uvmrun hang "ioctl-hang" "$_UM" "nvidia_native_tools_testboot_probe_timeout=2"
	_d=$(rowf "$URUN/summary.json" uvm-ioctl-suite detail)
	[ "$(ust uvm-ioctl-suite)" = fail ] && printf '%s' "$_d" | grep -q 'stopped after 2 s' && ok "uvm one-shot: a hanging ioctl suite is stopped at its deadline and the row says so" || no "uvm one-shot: the hang gave '$(ust uvm-ioctl-suite)': $_d"
	uvmrun hang2 "race-hang" "$_UM" "nvidia_native_tools_testboot_probe_timeout=2 nvidia_native_tools_testboot_uvm_race_seconds=1"
	_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
	[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'stopped after 7 s' && ok "uvm one-shot: hanging race loops are stopped after 5 x seconds + the deadline and the row says so" || no "uvm one-shot: the race hang gave '$(ust uvm-owner-race)': $_d"
	# a missing test program is a failed row naming the file; the others still run; nothing crashes
	_UM2=$T/mods-uvm-missing; rm -rf "$_UM2"; cp -R "$_UM" "$_UM2"; rm "$_UM2/uvm/uvm_owner_race"
	uvmrun miss - "$_UM2"
	_d=$(rowf "$URUN/summary.json" uvm-owner-race detail)
	[ "$(ust uvm-owner-race)" = fail ] && printf '%s' "$_d" | grep -q 'uvm_owner_race is missing' && ok "uvm one-shot: a missing test program is a failed row that names it" || no "uvm one-shot: the missing program gave '$(ust uvm-owner-race)': $_d"
	[ "$(ust uvm-ioctl-suite)" = pass ] && [ "$(ust uvm-owner-probe)" = pass ] && [ "$(ust uvm-unload)" = pass ] && [ "$(ust done)" = info ] && ok "uvm one-shot: with a program missing the other rows still run and the module is unloaded" || no "uvm one-shot: a missing program stopped the other rows"
	# a changed program is a failed row (not run)
	_UM3=$T/mods-uvm-hash; rm -rf "$_UM3"; cp -R "$_UM" "$_UM3"; printf 'x' >> "$_UM3/uvm/uvm_ioctl_test"
	uvmrun hash - "$_UM3"
	_d=$(rowf "$URUN/summary.json" uvm-ioctl-suite detail)
	[ "$(ust uvm-ioctl-suite)" = fail ] && printf '%s' "$_d" | grep -q 'not the hash' && ok "uvm one-shot: a test program that is not its hash is a failed row" || no "uvm one-shot: the changed program gave '$(ust uvm-ioctl-suite)': $_d"
	# a module that is not its hash is never loaded
	_UM4=$T/mods-uvm-kohash; rm -rf "$_UM4"; cp -R "$_UM" "$_UM4"; chmod u+w "$_UM4/uvm/nvidia-uvm.ko"; printf 'x' >> "$_UM4/uvm/nvidia-uvm.ko"
	uvmrun kohash - "$_UM4"
	[ "$(ust load-nvidia-uvm)" = fail ] && [ "$(ust uvm-ioctl-suite)" = not-run ] && ! grep -q 'nvidia-uvm' "$T/loaded" && ok "uvm one-shot: a module that is not its hash is not loaded, and its rows are not run" || no "uvm one-shot: the changed module: load '$(ust load-nvidia-uvm)', ioctl '$(ust uvm-ioctl-suite)', loaded $(cat "$T/loaded")"
	# a Linux-dependent module that reaches the boot is refused: ko-native-nvidia-uvm fails, nothing is loaded
	cp "$T/uvm-stubs/kldunload" "$T/uvm-stubs/chroot" "$T/uvm-stubs/stat" "$T/uvm-stubs/kldstat" "$T/uvm-stubs-linux/"
	uvmrun linux - "$_UM" "" "$T/uvm-stubs-linux"
	_d=$(rowf "$URUN/summary.json" ko-native-nvidia-uvm detail)
	[ "$(ust ko-native-nvidia-uvm)" = fail ] && printf '%s' "$_d" | grep -q 'linux64elf' && ! grep -q 'nvidia-uvm' "$T/loaded" && [ "$(ust uvm-ioctl-suite)" = not-run ] && [ ! -s "$T/kldunload.log" ] && ok "uvm one-shot: a Linux-dependent nvidia-uvm.ko is refused at boot: never loaded, its rows not run, nothing unloaded" || no "uvm one-shot: the Linux-dependent module: ko-native '$(ust ko-native-nvidia-uvm)' $_d, ioctl '$(ust uvm-ioctl-suite)', loaded $(cat "$T/loaded")"
	[ "$(ust done)" = info ] && ok "uvm one-shot: the run with a refused module still completes" || no "uvm one-shot: the refused module run did not complete"
	# without uvm/ the three rows stay static rows, as before, and nothing is loaded or unloaded for them
	uvmrun nouvm - "$T/mods"
	[ "$(ust uvm-ioctl-suite)" = not-available ] && [ ! -s "$T/kldunload.log" ] && ! grep -q 'nvidia-uvm' "$T/loaded" && ok "uvm one-shot: without uvm/ the uvm rows are static rows and nothing is loaded or unloaded" || no "uvm one-shot: without uvm/ the ioctl row is '$(ust uvm-ioctl-suite)'"
	# a module in an NVK stage list is refused (the .ko exemption is the uvm stage's only)
	mknvk "$T/nvk-ko"; cp "$STAGE/nvidia.ko" "$T/nvk-ko/lib/evil.ko"; printf 'SHA256 (lib/evil.ko) = %s\n' "$(sha256 -q "$T/nvk-ko/lib/evil.ko")" >> "$T/nvk-ko/SHA256.txt"
	_u=$(guard_nvk_stage "$T/nvk-ko"); _us=$?
	[ "$_us" = 1 ] && printf '%s' "$_u" | grep -q 'is a module' && ok "guard_nvk_stage: a .ko in the NVK list is refused" || no "guard_nvk_stage: a .ko in the list gave $_us: $_u"
