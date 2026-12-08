#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_tools_kit_test.sh, part 6 of 8: rc one shot
# Sourced by native_tools_kit_test.sh; not a program of its own.
#

	# (f) the rc one-shot, foreground, stubbed system commands
	S=$T/stubs; mkdir -p "$S" "$T/dev" "$T/kitroot/static-rows" "$T/mods" "$T/copyout"
	ln -s /dev/null "$T/dev/nvidia1"; ln -s /dev/null "$T/dev/nvidiactl"; ln -s /dev/null "$T/dev/nvidia-modeset"
	for _f in nvidia.ko nvidia-modeset.ko nvidia_gsp_ga10x_fw.ko nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe; do cp "$STAGE/$_f" "$T/mods/"; done
	cp "$SHAFILE" "$T/kitroot/SHA256.txt"
	for _f in guard.sh summarize.py gpu-detect.sh; do cp "$KIT/$_f" "$T/kitroot/"; done
	mkdir -p "$T/kitroot/repo"; ( cd "$repo" && tar -cf - tests/libnvrm SOURCES lib/libnvrm/schema ) | tar -xf - -C "$T/kitroot/repo"
	cp "$R"/usr/local/share/nvidia-native-tools-test/static-rows/* "$T/kitroot/static-rows/"
	echo > "$T/loaded"
	cat > "$S/kldstat" <<EOF
#!/bin/sh
case "\$*" in
"-q -m nvidia") grep -qx nvidia "$T/loaded" ;;
"-q -n nvidia_gsp_ga10x_fw") grep -qx nvidia_gsp_ga10x_fw "$T/loaded" ;;
-v)
	echo "Id Refs Address                Size Name"
	echo " 1  164 0xffff000000000000  1594e28 kernel (/boot/kernel/kernel)"
	_i=2; for _m in \$(cat "$T/loaded"); do echo " \$_i    1 0xffff0005ce600000   993000 \$_m.ko (/x/\$_m.ko)"; _i=\$((_i + 1)); done ;;
*) exit 0 ;;
esac
EOF
	cat > "$S/kldload" <<EOF
#!/bin/sh
_b=\${1##*/}; echo "\${_b%.ko}" >> "$T/loaded"
EOF
	cat > "$S/sysctl" <<'EOF'
#!/bin/sh
case "$*" in
"compat.linux") echo "sysctl: unknown oid 'compat.linux'" >&2; exit 1 ;;
"-n kern.panic_reboot_wait_time debug.debugger_on_panic") printf '5\n0\n' ;;
"-n dev.nvidia.1.%parent") echo vgapci1 ;;
"-n dev.vgapci.1.%location") echo "slot=1 function=0 dbsf=pci13:1:0:0" ;;
"-n kern.bootfile") echo /boot/kernel/kernel ;;
*) exit 0 ;;
esac
EOF
	cat > "$S/pciconf" <<'EOF'
#!/bin/sh
case "$*" in
-l) printf 'vgapci0@pci12:3:0:0:\tclass=0x030000 rev=0xc7 hdr=0x00 vendor=0x1002 device=0x7480 subvendor=0x1849 subdevice=0x5313\nvgapci1@pci13:1:0:0:\tclass=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1462 subdevice=0x5351\nvgapci2@pci14:1:0:0:\tclass=0x030000 rev=0x52 hdr=0x00 vendor=0x1a03 device=0x2000 subvendor=0x1a03 subdevice=0x2000\n' ;;
"-l vgapci1") printf 'vgapci1@pci13:1:0:0:\tclass=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1462 subdevice=0x5351\n' ;;
*) exit 0 ;;
esac
EOF
	cat > "$S/dmesg" <<'EOF'
#!/bin/sh
echo "dmesg stub"
# The marker of the channel probe: the kernel log of the run has to be
# captured after the probe, so the marker is in it.  The probe's output
# file is the proof that the probe ran.
for _f in "$KIT_TEST_WORK"/work/*/nvrm-info/chan_probe.txt; do
	if [ -f "$_f" ]; then echo "NVRM: kit-chan-probe-marker"; break; fi
done
EOF
	printf '#!/bin/sh\nprintf "t\\tNR\\n"\n' > "$S/bectl"
	# the RM message rule: the kit sets it in the kernel environment before
	# the driver is loaded and takes it away after the probes.  The stub
	# keeps the value in a file, so the run never touches the host's kernel
	# environment and the rows mean something.
	mk_kenv_stub "$S/kenv"
	# The stub of kenv must not turn the path it was given into code: the
	# file that holds the value is named in the environment, never written
	# into the generated source.
	mk_kenv_stub "$T/kenv-hostile"
	# A path with a space, a quote and a newline in it keeps the value.
	_hd="$T/kenv value\"quote
newline"
	KENV_VALUE_FILE="$_hd" "$T/kenv-hostile" 'hw.nvidia.registry.RmMsg=chan' >/dev/null 2>&1
	_hv=$(KENV_VALUE_FILE="$_hd" "$T/kenv-hostile" hw.nvidia.registry.RmMsg 2>/dev/null)
	[ "$_hv" = "chan" ] && ok "the kenv stub kept the value in the file it was given" || no "the kenv stub lost the value: '${_hv:-nothing}'"
	# A path with a semicolon in it must not run the command it carries.
	_hd2="$T/kenv; touch $T/kenv-pwned"
	KENV_VALUE_FILE="$_hd2" "$T/kenv-hostile" 'hw.nvidia.registry.RmMsg=chan' >/dev/null 2>&1
	[ -e "$T/kenv-pwned" ] && no "the kenv stub ran a command out of the path it was given" || ok "the kenv stub ran no command out of the path it was given"
	printf '#!/bin/sh\n[ "$*" = "-n linux_enable" ] && echo NO\n' > "$S/sysrc"
	printf '#!/bin/sh\necho "chown $*" >> "%s/chown.log"\n[ "${RC_CHOWN_FAIL:-0}" = 1 ] && exit 1\nexit 0\n' "$T" > "$S/chown"
	printf '#!/bin/sh\necho "testboot-return $*" > "%s/returned"\n' "$T" > "$T/return"
	chmod 0755 "$S"/* "$T/return"
	rc_env() {
		if [ "${RC_UNSET_SHUTDOWN:-0}" = 1 ]; then
			env -u nvidia_native_tools_testboot_shutdown "$@"
		else
			env nvidia_native_tools_testboot_shutdown="${RC_SHUTDOWN:-$nvidia_native_tools_testboot_shutdown}" "$@"
		fi
	}
	rcrun() {	# rcrun <work dir> <copy-out dir> <return script> [extra stub dir first in PATH] [the file the kenv stub keeps the value in]
		rc_env PATH="${4:+$4:}$S:$PATH" KENV_VALUE_FILE="${5:-$T/kenv.value}" nvidia_native_tools_testboot_enable=YES nvidia_native_tools_testboot_foreground=YES \
		    nvidia_native_tools_testboot_kit="$T/kitroot" nvidia_native_tools_testboot_mods="$T/mods" \
		    nvidia_native_tools_testboot_work="$1" nvidia_native_tools_testboot_fallback="$1.fallback" \
		    nvidia_native_tools_testboot_copyout="$2" nvidia_native_tools_testboot_return="$3" \
		    nvidia_native_tools_testboot_devdir="$T/dev" nvidia_native_tools_testboot_lkpi="${LK# }" nvidia_native_tools_testboot_vram=$BOARD_VRAM_BYTES nvidia_native_tools_testboot_vram_reserve=$BOARD_VRAM_RESERVE_MAX_BYTES nvidia_native_tools_testboot_sm=$BOARD_SM \
		    nvidia_native_tools_testboot_lockfile="${RC_LOCK:-$T/nolock}" nvidia_native_tools_testboot_version="$T/nover" nvidia_native_tools_testboot_owner="${RC_OWNER:-}" ${RC_EXTRA:-} \
		    sh "${RC_SCRIPT:-$KIT/nvidia_native_tools_testboot}" onestart > "$1.out" 2>&1
		ls -d "$1"/* 2> /dev/null | head -1
	}
	RC_OWNER=kitowner
	# The value that was in the kernel environment before the run: the run
	# must put it back when it ends, and must never lose it.
	printf 'the administrators own rule' > "$T/kenv.value"
	RUN=$(rcrun "$T/work" "$T/copyout" "$T/return")
	reap_stub_children
	_kv=$(cat "$T/kenv.value" 2> /dev/null)
	[ "$_kv" = "the administrators own rule" ] && ok "rc one-shot: the value that was in the kernel environment before the run is back" || no "rc one-shot: the value that was in the kernel environment before the run is '${_kv:-gone}', not the one that was there"
	grep -q '"row":"deadman","status":"pass","detail":".*stubbed shutdown .* is used' "$RUN/results.jsonl" 2> /dev/null && ok "G3 control: the same stub on a hand run (onestart) is used (decided: a stub cannot reboot)" || no "G3 control: the stub on a hand run was not used: $(grep '"row":"deadman"' "$RUN/results.jsonl" 2> /dev/null)"
	if [ -z "$RUN" ]; then no "the rc one-shot made no run directory: $(cat "$T/work.out")"; else
		st() { /usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print([r["status"] for r in d["rows"] if r["name"]==sys.argv[2]][0])' "${2:-$RUN}/summary.json" "$1" 2> /dev/null; }
		for _p in deadman:pass ko-native-nvidia:pass ko-native-nvidia-modeset:pass panic-settings:pass linux-enable:pass env-before:pass rm-msg:pass load:pass env-loaded:pass gpu-node:pass gpu-detect-native:pass root-open:pass gpu-verify:pass nvidiactl-open:pass modeset-open:pass nvrm-info-native:pass nvrm-info-no-new-module:pass cuda-mem:not-available cuda-native-launch:fail uvm-ioctl-suite:$UVM_WANT prime-import:$PRIME_WANT render-uapi:not-available env-after:pass env-after-delta:pass rm-msg-off:pass done:info; do
			_r=${_p%%:*}; _w=${_p#*:}; _g=$(st "$_r")
			[ "$_g" = "$_w" ] && ok "rc one-shot: row $_r is $_w" || no "rc one-shot: row $_r is '${_g:-missing}', wanted $_w"
		done
		_n=$(st nvrm-info); case $_n in pass | fail) ok "rc one-shot: nvrm-info ran (status $_n; no driver on the host, so fail is expected here)" ;; *) no "rc one-shot: nvrm-info is $_n" ;; esac
		_n2=$(st nvrm-s2-memory); case $_n2 in pass | fail) ok "rc one-shot: nvrm-s2-memory ran (status $_n2; the memory probe needs the driver, so fail is expected here)" ;; *) no "rc one-shot: nvrm-s2-memory is $_n2" ;; esac
		_n3=$(st nvrm-s3-channel); case $_n3 in pass | fail) ok "rc one-shot: nvrm-s3-channel ran (status $_n3; the channel probe needs the driver, so fail is expected here)" ;; *) no "rc one-shot: nvrm-s3-channel is $_n3" ;; esac
		_n4=$(st nvrm-s4-launch); case $_n4 in pass | fail) ok "rc one-shot: nvrm-s4-launch ran (status $_n4; the launch probe needs the driver, so fail is expected here)" ;; *) no "rc one-shot: nvrm-s4-launch is $_n4" ;; esac
		_cl=$(rowf "$RUN/summary.json" cuda-native-launch detail)
		printf '%s' "$_cl" | grep -q 'does not carry libcuda.so.1 cuda_launch_probe nvptx-compile' && ok "rc one-shot: a stage with no native CUDA file makes cuda-native-launch a fail that names the three missing files" || no "rc one-shot: the cuda-native-launch detail is: $_cl"
		grep -q 'pass .*/mods/nvrm-info is a FreeBSD-branded ELF' "$RUN/nvrm-info.execs" && ok "rc one-shot: the trace checked nvrm-info itself" || no "rc one-shot: nvrm-info is not in nvrm-info.execs"
		grep -q 'selected_node": "'"$T"'/dev/nvidia1"' "$RUN/gpu-detect.json" && ok "rc one-shot: gpu-detect chose nvidia1 (the BMC and the AMD card excluded)" || no "rc one-shot: gpu-detect did not choose nvidia1"
		[ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "rc one-shot: testboot-return is called with the normal BE" || no "rc one-shot: testboot-return was not called: $(cat "$T/returned" 2> /dev/null)"
		_c=$T/copyout/$(basename "$RUN")
		[ -f "$_c/summary.json" ] && ok "rc one-shot: the run is copied out" || no "rc one-shot: the run is not copied out"
		[ -f "$_c/testboot-return.txt" ] && grep -q 'testboot-return exit' "$_c/rc.log" && ok "rc one-shot: testboot-return.txt and the full rc.log reach the copy-out" || no "rc one-shot: the return record is not in the copy-out"
		[ "$(stat -f %Lp "$_c")" = 700 ] && ok "rc one-shot: the copy-out directory is 0700" || no "rc one-shot: the copy-out directory is $(stat -f %Lp "$_c")"
		_m=$(stat -f %Lp "$_c/summary.json" 2> /dev/null)
		[ "$_m" = 600 ] && ok "rc one-shot: the files of the copy-out are 0600" || no "rc one-shot: summary.json of the copy-out is mode ${_m:-none}, not 0600"
		grep -q '^chown -h -- kitowner \.$' "$T/chown.log" 2> /dev/null && ok "rc one-shot: the run directory is given to the owner that make-be.sh recorded" || no "rc one-shot: the run directory was not given to the owner: $(head -2 "$T/chown.log" 2> /dev/null)"
		grep -q '^chown -h -- kitowner summary\.json$' "$T/chown.log" 2> /dev/null && ok "rc one-shot: the files of the run are given to the owner" || no "rc one-shot: the files of the run were not given to the owner: $(head -2 "$T/chown.log" 2> /dev/null)"
		grep -q '"verdict": "fail"\|"verdict": "incomplete"' "$RUN/summary.json" && ok "rc one-shot: the verdict is not pass with rows that cannot run natively" || no "rc one-shot: verdict $(grep '"verdict"' "$RUN/summary.json")"
		# The kernel log of the run has to be taken after the channel probe:
		# the marker the probe leaves is in it (the probe's output file is
		# what the stub of dmesg looks for).
		if [ -f "$RUN/nvrm-info/dmesg-nvrm.txt" ]; then
			grep -q 'kit-chan-probe-marker' "$RUN/nvrm-info/dmesg-nvrm.txt" && ok "rc one-shot: the kernel log of the run was taken after the channel probe" || no "rc one-shot: the kernel log of the run was taken before the channel probe: $(wc -l < "$RUN/nvrm-info/dmesg-nvrm.txt") lines, no marker of the probe"
			if [ -f "$RUN/nvrm-info/dmesg-nvrm-before.txt" ]; then
				grep -q 'kit-chan-probe-marker' "$RUN/nvrm-info/dmesg-nvrm-before.txt" && no "rc one-shot: the kernel log before the probes holds the marker of the probe" || ok "rc one-shot: the kernel log before the probes has no marker of the probe"
			else
				no "rc one-shot: there is no kernel log from before the probes"
			fi
		else
			no "rc one-shot: there is no kernel log of the run"
		fi
	fi
	# A run that failed must not leave the RM message rule in the kernel
	# environment: there was none before it, and there must be none after it.
	mkdir -p "$T/stubs-fail"
	cat > "$T/stubs-fail/kldload" <<'EOF'
#!/bin/sh
exit 1
EOF
	chmod 0755 "$T/stubs-fail/kldload"
	echo > "$T/loaded"
	rm -f "$T/kenv-fail.value"
	rcrun "$T/work-fail" "$T/copyout-fail" "$T/return" "$T/stubs-fail" "$T/kenv-fail.value" >/dev/null 2>&1
	_kf=$(ls -d "$T/work-fail"/* 2> /dev/null | head -1)
	if ! grep -q '"row":"rm-msg","status":"pass"' "$_kf/results.jsonl" 2> /dev/null; then
		no "the run that had to fail never put the RM message rule in place: the check proves nothing"
	elif [ -e "$T/kenv-fail.value" ]; then
		no "a run that failed left the RM message rule in the kernel environment: $(cat "$T/kenv-fail.value" 2>/dev/null)"
	else
		ok "a run that failed left no RM message rule in the kernel environment (the rule was in place before the failure)"
	fi
	# The restore must not have been refused by kenv (the boot 9 failure: an
	# option kenv does not have): its log is empty, and the stub of kenv
	# refuses an unknown option like the real one.
	if [ -s "$_kf/rm-msg-restore.txt" ]; then
		no "the restore of the RM message rule was refused by kenv: $(cat "$_kf/rm-msg-restore.txt")"
	else
		ok "the restore of the RM message rule drew no message from kenv"
	fi
	KENV_VALUE_FILE="$T/kenv-d.value" "$S/kenv" -d hw.nvidia.registry.RmMsg >/dev/null 2>&1 && no "the kenv stub accepts -d, which the real kenv refuses" || ok "the kenv stub refuses -d like the real kenv"
	# A run with no value before it and a clean finish: rm-msg-off passes
	# and no value stays.
	if grep -q '"row":"rm-msg-off","status":"fail"' "$_kf/results.jsonl" 2> /dev/null; then
		no "rm-msg-off failed in a run that had no value before it: $(grep '"row":"rm-msg-off"' "$_kf/results.jsonl")"
	else
		ok "rm-msg-off does not fail in a run that had no value before it"
	fi
	# A value another administrator puts there while the run is going is left
	# alone: only the value the run itself put there is taken away.
	mkdir -p "$T/stubs-other"
	cat > "$T/stubs-other/kldload" <<'EOF'
#!/bin/sh
# another administrator changes the value while the run is going
printf 'another administrators value' > "$KENV_VALUE_FILE"
exit 1
EOF
	chmod 0755 "$T/stubs-other/kldload"
	echo > "$T/loaded"
	rm -f "$T/kenv-other.value"
	rcrun "$T/work-other" "$T/copyout-other" "$T/return" "$T/stubs-other" "$T/kenv-other.value" >/dev/null 2>&1
	_ko=$(cat "$T/kenv-other.value" 2>/dev/null)
	_ko2=$(ls -d "$T/work-other"/* 2> /dev/null | head -1)
	if ! grep -q '"row":"rm-msg","status":"pass"' "$_ko2/results.jsonl" 2> /dev/null; then
		no "the run that had to fail never put the RM message rule in place: the check proves nothing"
	elif [ "$_ko" = "another administrators value" ]; then
		ok "a value another administrator put there while the run was going is left alone"
	else
		no "the value another administrator put there is '${_ko:-gone}'"
	fi
	# the hand-over of the copy to the owner, on its own: the function of the rc script, taken out of it
	sed -n '/^own_run()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/own_run.sh"
	if [ -s "$T/own_run.sh" ]; then
		. "$T/own_run.sh"
		nvidia_native_tools_testboot_owner=$(id -un)
		# a run directory that is a link in its place: the directory it points at must not be touched
		mkdir -p "$T/own-target"; chmod 0700 "$T/own-target"
		ln -s "$T/own-target" "$T/own-link"
		own_run "$T/own-link" "1:2" > "$T/own-link.out" 2>&1
		[ "$(stat -f %Lp "$T/own-target")" = 700 ] && ok "own_run: a run directory that is a link is not touched" || no "own_run: the directory the link points at is mode $(stat -f %Lp "$T/own-target")"
		# a file with more than one link is not given away: it is a file the owner could have planted
		printf 'planted\n' > "$T/own-sentinel"; chmod 0644 "$T/own-sentinel"
		mkdir -p "$T/own-dir"; printf 'x\n' > "$T/own-dir/f"; ln "$T/own-sentinel" "$T/own-dir/hard"
		own_run "$T/own-dir" "$(stat -f '%d:%i' "$T/own-dir")" > "$T/own-dir.out" 2>&1
		[ "$(stat -f %Lp "$T/own-sentinel")" = 644 ] && ok "own_run: a file with more than one link is left alone" || no "own_run: the planted link was given away: the sentinel is mode $(stat -f %Lp "$T/own-sentinel")"
		[ "$(stat -f %Lp "$T/own-dir/f")" = 600 ] && ok "own_run: the files of the run are 0600" || no "own_run: the file of the run is mode $(stat -f %Lp "$T/own-dir/f")"
		[ "$(stat -f %Lp "$T/own-dir")" = 700 ] && ok "own_run: the run directory is 0700" || no "own_run: the run directory is mode $(stat -f %Lp "$T/own-dir")"
		# a chown that fails: the message names the directory, and the run stays as it is
		mkdir -m 0700 "$T/own-fail"; printf 'x\n' > "$T/own-fail/f"
		nvidia_native_tools_testboot_owner=nosuchuserhere
		own_run "$T/own-fail" "$(stat -f '%d:%i' "$T/own-fail")" > "$T/own-fail.out" 2>&1
		grep -q "the run directory $T/own-fail could not be given to nosuchuserhere" "$T/own-fail.out" \
		    && ok "own_run: a failed chown says which directory could not be given" \
		    || no "own_run: the failed chown is not reported with the directory: $(cat "$T/own-fail.out")"
		[ "$(stat -f %Lp "$T/own-fail")" = 700 ] && ok "own_run: a failed chown leaves the run directory as it was" || no "own_run: the run directory is mode $(stat -f %Lp "$T/own-fail")"
		nvidia_native_tools_testboot_owner=$(id -un)
	else
		no "own_run: the function of the rc script could not be read"
	fi
	# a copy-out path with a symbolic link in it is refused; the run stays in the boot environment
	mkdir -p "$T/elsewhere"; ln -s "$T/elsewhere" "$T/linked"
	RUN2=$(rcrun "$T/work2" "$T/linked/out" "$T/return")
	reap_stub_children
	[ -z "$(ls "$T/elsewhere")" ] && grep -q 'COULD NOT copy' "$RUN2/rc.log" && ok "rc one-shot: a copy-out through a symbolic link is refused" || no "rc one-shot: the copy went through the symbolic link ($(ls "$T/elsewhere"))"
	# a failed return still leaves its record in the copy-out
	printf '#!/bin/sh\necho "bectl activate failed"\nexit 1\n' > "$T/return-bad"; chmod 0755 "$T/return-bad"
	RUN3=$(rcrun "$T/work3" "$T/copyout3" "$T/return-bad")
	reap_stub_children
	grep -q 'bectl activate failed' "$T/copyout3/$(basename "$RUN3")/testboot-return.txt" 2> /dev/null && ok "rc one-shot: a failed return is recorded in the copy-out" || no "rc one-shot: the failed return is not in the copy-out"
	# the chown of the copy fails: the log says which directory could not be given, and the run stays as it is
	echo > "$T/loaded"
	RC_CHOWN_FAIL=1; export RC_CHOWN_FAIL
	RUN3b=$(rcrun "$T/work3b" "$T/copyout3b" "$T/return")
	unset RC_CHOWN_FAIL
	reap_stub_children
	_c3b=$T/copyout3b/$(basename "$RUN3b")
	grep -q "the run directory $_c3b could not be given to kitowner" "$RUN3b/rc.log" 2> /dev/null \
	    && ok "rc one-shot: a failed chown of the copy says which directory could not be given" \
	    || no "rc one-shot: the failed chown is not reported with the directory: $(grep 'could not be given' "$RUN3b/rc.log" 2> /dev/null)"
	[ "$(stat -f %Lp "$_c3b" 2> /dev/null)" = 700 ] && ok "rc one-shot: a failed chown leaves the copy as it was" || no "rc one-shot: the copy is mode $(stat -f %Lp "$_c3b" 2> /dev/null)"
	# a module that does not load: the rows after it are not-run
	mkdir -p "$T/kfail"; printf '#!/bin/sh\necho "kldload: cannot load $1" >&2\nexit 1\n' > "$T/kfail/kldload"; chmod 0755 "$T/kfail/kldload"
	echo > "$T/loaded"
	RUN4=$(rcrun "$T/work4" "$T/copyout4" "$T/return" "$T/kfail")
	reap_stub_children
	_bad=
	for _r in gpu-node root-open gpu-verify nvidiactl-open modeset-open nvrm-info nvrm-info-native nvrm-info-no-new-module cuda-mem nvrm-s2-memory nvrm-s3-channel nvrm-s4-launch nvk-nvrm-vulkan; do
		[ "$(st "$_r" "$RUN4")" = not-run ] || _bad="$_bad $_r=$(st "$_r" "$RUN4")"
	done
	[ -z "$_bad" ] && ok "rc one-shot: after a failed load every later row is not-run" || no "rc one-shot: after a failed load:$_bad"
	# a dead-man timer that is not pending: nothing is loaded
	mkdir -p "$T/dmfail"; printf '#!/bin/sh\nexit 1\n' > "$T/dmfail/shutdown"; chmod 0755 "$T/dmfail/shutdown"
	echo > "$T/loaded"
	RC_SHUTDOWN=$T/dmfail/shutdown
	RUN5=$(rcrun "$T/work5" "$T/copyout5" "$T/return")
	unset RC_SHUTDOWN
	reap_stub_children
	[ -z "$(tr -d '\n' < "$T/loaded")" ] && [ "$(st deadman "$RUN5")" = fail ] && [ "$(st load-nvidia "$RUN5")" = not-run ] && grep -q '"verdict": "fail"' "$RUN5/summary.json" \
	    && ok "rc one-shot: without a pending dead-man timer nothing is loaded and the verdict is fail" || no "rc one-shot: dead-man not pending: loaded '$(tr '\n' ' ' < "$T/loaded")', deadman $(st deadman "$RUN5"), load-nvidia $(st load-nvidia "$RUN5")"
	# an evidence file that claims pass is not trusted
	cp "$T/kitroot/static-rows/render-uapi" "$T/render-uapi.save"; chmod u+w "$T/kitroot/static-rows/render-uapi"; printf 'pass\nplanted\n' > "$T/kitroot/static-rows/render-uapi"
	echo > "$T/loaded"
	RUN6=$(rcrun "$T/work6" "$T/copyout6" "$T/return")
	reap_stub_children
	cp "$T/render-uapi.save" "$T/kitroot/static-rows/render-uapi"
	[ "$(st render-uapi "$RUN6")" = error ] && ok "rc one-shot: a static row whose evidence says pass is an error" || no "rc one-shot: render-uapi with a planted pass is $(st render-uapi "$RUN6")"
	[ "$(st load-nvidia_gsp_ga10x_fw "$RUN4")" = fail ] && ok "rc one-shot: the failed load is a fail row" || no "rc one-shot: load-nvidia_gsp_ga10x_fw is $(st load-nvidia_gsp_ga10x_fw "$RUN4")"

	# Exact-pid cancellation: the recorded child dies, while an earlier same-named decoy stays alive.
	cat > "$T/return-hold" <<EOF
#!/bin/sh
_c=\$(tail -1 "$T/shutdown-children" 2> /dev/null)
printf '%s %s\n' "\$_c" "\$(ps -o uid= -o comm= -p "\$_c" 2> /dev/null | tr -d ' ')" > "$T/hold-seen"
exit 3
EOF
	chmod 0755 "$T/return-hold"; rm -f "$T/hold-seen"
	echo > "$T/loaded"
	"$SENT/shutdown-child/shutdown" 300 &
	DM_DECOY=$!
	RUNC=$(rcrun "$T/work-cancel" "$T/copyout-cancel" "$T/return-hold")
	_cancel_pid=$(sed -n 's/.*\[pid \([0-9][0-9]*\)\].*/\1/p' "$RUNC/deadman.txt" 2> /dev/null | head -1)
	case $_cancel_pid in
	'' | *[!0-9]*) no "exact-pid cancellation: no numeric child pid was recorded" ;;
	*)
		[ "$(cat "$T/hold-seen" 2> /dev/null)" = "$_cancel_pid $(id -u)shutdown" ] && ok "F6 the recorded child $_cancel_pid was a live shutdown of ours just before the cancel" || no "F6 the recorded child was not a live shutdown before the cancel: '$(cat "$T/hold-seen" 2> /dev/null)'"
		[ -z "$(ps -o uid= -o comm= -p "$_cancel_pid" 2> /dev/null | tr -d ' ')" ] && ok "exact-pid cancellation killed the recorded child $_cancel_pid" || no "exact-pid cancellation left child $_cancel_pid alive"
		[ "$(ps -o uid= -o comm= -p "$DM_DECOY" 2> /dev/null | tr -d ' ')" = "$(id -u)shutdown" ] && ok "exact-pid cancellation leaves the same-named decoy $DM_DECOY alive" || no "exact-pid cancellation killed or lost the decoy $DM_DECOY"
		grep -qF "killed only the confirmed dead-man shutdown pid $_cancel_pid" "$RUNC/results.jsonl" && ok "exact-pid cancellation records the confirmed pid" || no "exact-pid cancellation has no exact-pid row"
		;;
	esac
	grep -q 'nvidia_native_tools_testboot dead-man' "$T/shutdown-args" && ok "the foreground stub receives the dead-man wall message" || no "the foreground stub did not receive the dead-man wall message"
	reap_stub_children
	kill "$DM_DECOY" 2> /dev/null || :; wait "$DM_DECOY" 2> /dev/null || :; DM_DECOY=

	# A child that exited before cancellation is named in a fail row, and no other process is killed.
	cat > "$T/return-gone" <<EOF
#!/bin/sh
_gone=\$(tail -1 "$T/shutdown-children" 2> /dev/null)
case \$_gone in '' | *[!0-9]*) ;; *) kill "\$_gone" 2> /dev/null || : ;; esac
exit 3
EOF
	chmod 0755 "$T/return-gone"
	echo > "$T/loaded"
	RUNG=$(rcrun "$T/work-gone" "$T/copyout-gone" "$T/return-gone")
	grep -q '"row":"deadman-cancel","status":"fail","detail":"dead-man pid .* is no longer a shutdown owned by uid .*; killed nothing"' "$RUNG/results.jsonl" \
	    && ok "cancellation of an already-gone pid says so and kills nothing" || no "cancellation of an already-gone pid did not produce the refusal row"
	reap_stub_children
	# A pid with a leading zero is not the pid it looks like: the shell's ps reads "08" as the pid 8, so the dead-man
	# would be confirmed (and another process killed) on a pid the caller never named.  The stub ps answers for every
	# pid, so only the check itself can refuse one.
	mkdir -p "$T/psstub"
	printf '#!/bin/sh\necho "$(id -u)shutdown"\n' > "$T/psstub/ps"
	chmod 0755 "$T/psstub/ps"
	sed -n '/^dm_confirm[[:space:]]*()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/dm_confirm.fn"
	[ -s "$T/dm_confirm.fn" ] && ok "the dead-man pid confirmation is in the rc script" || no "dm_confirm is missing from the rc script"
	sh -c 'PATH="$1:$PATH"; . "$2"; dm_confirm "$3" "$4"' dm "$T/psstub" "$T/dm_confirm.fn" 12345 "$(id -u)"
	[ $? -eq 0 ] && ok "the dead-man confirms a plain pid (control: the stub and the check agree)" || no "the dead-man refused the plain pid 12345: the stub or the check is wrong"
	for _p in 08 09 010 0; do
		sh -c 'PATH="$1:$PATH"; . "$2"; dm_confirm "$3" "$4"' dm "$T/psstub" "$T/dm_confirm.fn" "$_p" "$(id -u)"
		[ $? -ne 0 ] && ok "the dead-man confirms no pid with a leading zero ('$_p')" || no "the dead-man confirmed the pid '$_p': the shell's ps reads it as another pid"
	done
	# the dead-man minutes refuse a leading zero as well (that check was already there): the row fails, the run ends
	# and the return to the safe boot environment is called
	RC_EXTRA="nvidia_native_tools_testboot_deadman=08"
	RUND=$(rcrun "$T/work-dm08" "$T/copyout-dm08" "$T/return")
	RC_EXTRA=
	reap_stub_children
	_d=$(rowf "$RUND/summary.json" deadman detail 2> /dev/null)
	[ "$(st deadman "$RUND")" = fail ] && printf '%s' "$_d" | grep -q 'not a positive number of minutes' && [ "$(st done "$RUND")" = info ] && [ "$(cat "$T/returned" 2> /dev/null)" = "testboot-return cloudbsd-current" ] && ok "rc one-shot: a dead-man value with a leading zero ('08') fails the deadman row; the run ends and the return is called" || no "rc one-shot: the dead-man value '08': deadman '$(st deadman "$RUND")' $_d, done '$(st done "$RUND")', returned '$(cat "$T/returned" 2> /dev/null)'"

	# G3: replace the sole real-path literal in a copy, then run that copy as non-root with no override.
	RC_G3=$T/rc-g3-sentinel
	_real_count=$(grep -oF '/sbin/shutdown' "$KIT/nvidia_native_tools_testboot" | wc -l | tr -d ' ')
	_g3_ready=1
	if [ "$_real_count" != 1 ]; then
		no "G3 requires exactly one real shutdown path in the original, found $_real_count"
		_g3_ready=0
	else
		sed "s|/sbin/shutdown|$SENT2/real-shutdown|" "$KIT/nvidia_native_tools_testboot" > "$RC_G3"
		_copy_count=$(grep -oF '/sbin/shutdown' "$RC_G3" | wc -l | tr -d ' ')
		if [ "$_copy_count" != 0 ] || cmp -s "$KIT/nvidia_native_tools_testboot" "$RC_G3"; then
			no "G3 sentinel substitution did not make a distinct copy without the real path"
			_g3_ready=0
		else
			ok "G3 control copy has no real shutdown path and differs from the original"
		fi
	fi
	rm -f "$SENT2/hits"
	if [ "$_g3_ready" = 1 ]; then
		RC_SCRIPT=$RC_G3; RC_UNSET_SHUTDOWN=1
		RUN_G3=$(rcrun "$T/work-g3" "$T/copyout-g3" "$T/return-hold")
		unset RC_SCRIPT RC_UNSET_SHUTDOWN
		if [ -n "$RUN_G3" ] && [ -f "$RUN_G3/results.jsonl" ]; then
			grep -q '"row":"deadman","status":"fail","detail":"REFUSED: not calling shutdown: uid [0-9][0-9]* is not 0: this boot is NOT protected against a hang"' "$RUN_G3/results.jsonl" \
			    && ok "G3 non-root onestart refuses the real default, names uid, keeps the suffix (F8)" || no "G3 did not produce the uid refusal row: $(grep '"row":"deadman"' "$RUN_G3/results.jsonl")"
			[ "$(grep -c '"row":"deadman",' "$RUN_G3/results.jsonl")" = 1 ] && ok "G3 refusal writes one deadman row" || no "G3 refusal did not write exactly one deadman row"
			grep -q '"row":"deadman-cancel","status":"fail","detail":"no confirmed dead-man shutdown pid was recorded; killed nothing"' "$RUN_G3/results.jsonl" \
			    && ok "cancellation with no recorded pid says so and kills nothing" || no "cancellation with no recorded pid did not produce the refusal row"
		else
			no "G3 sentinel copy made no run directory"
		fi
		# F1: at an rc boot (autoboot=yes) a stub override is ignored: the real conditions apply (here the uid fails), the stub is not called
		: > "$T/shutdown-args"
		RC_SCRIPT=$RC_G3; RC_EXTRA="autoboot=yes rc_fast=yes"
		RUN_F1=$(rcrun "$T/work-f1" "$T/copyout-f1" "$T/return")
		unset RC_SCRIPT RC_EXTRA
		reap_stub_children
		grep -q '"row":"deadman","status":"fail","detail":"REFUSED: not calling shutdown: uid [0-9][0-9]* is not 0' "$RUN_F1/results.jsonl" 2> /dev/null && [ ! -s "$T/shutdown-args" ] && [ ! -s "$SENT2/hits" ] \
		    && ok "F1 at an rc boot the stub override is ignored: refused by the real conditions, stub never called" || no "F1 the stub override was honoured at an rc boot: $(grep '"row":"deadman"' "$RUN_F1/results.jsonl" 2> /dev/null) args '$(cat "$T/shutdown-args")'"
		# F4: a lock file stops the arm before shutdown is called
		: > "$T/shutdown-args"; : > "$T/lockf"
		RC_LOCK=$T/lockf
		RUN_F4=$(rcrun "$T/work-f4" "$T/copyout-f4" "$T/return")
		unset RC_LOCK
		reap_stub_children
		grep -q '"row":"deadman","status":"fail","detail":"the dead-man timer is not pending (lock file .* exists): shutdown was not called: this boot is NOT protected against a hang"' "$RUN_F4/results.jsonl" 2> /dev/null && [ ! -s "$T/shutdown-args" ] \
		    && ok "F4 a lock file is checked before shutdown is called (stub not called)" || no "F4 lock file: stub called or wrong row: $(grep '"row":"deadman"' "$RUN_F4/results.jsonl" 2> /dev/null) args '$(cat "$T/shutdown-args")'"
		# G3 (fix 3): an override that is not an absolute, executable, non-setuid file is not a stub: the real conditions apply (non-root: refused)
		cp "$nvidia_native_tools_testboot_shutdown" "$T/shutdown-stub-suid"; chmod 4755 "$T/shutdown-stub-suid"	# a file mode on our own copy of the stub
		for _ov in "true:true" "relative:stubs/shutdown-rel" "setuid:$T/shutdown-stub-suid"; do
			_on=${_ov%%:*}; _ow=${_ov#*:}
			: > "$T/shutdown-args"; rm -f "$SENT2/hits"
			RC_SCRIPT=$RC_G3; RC_SHUTDOWN=$_ow
			RUN_OV=$(rcrun "$T/work-ov-$_on" "$T/copyout-ov-$_on" "$T/return")
			unset RC_SCRIPT RC_SHUTDOWN
			reap_stub_children
			grep -q '"row":"deadman","status":"fail","detail":"REFUSED: not calling shutdown: ' "$RUN_OV/results.jsonl" 2> /dev/null && [ ! -s "$T/shutdown-args" ] && [ ! -e "$SENT2/hits" ] && [ ! -e "$SENT/hits" ] \
			    && ok "G3 override '$_ow' ($_on) is refused as non-root: REFUSED row, empty stub log, no sentinel hit" || no "G3 override $_on: wrong row or the stub/sentinel was reached: $(grep '"row":"deadman"' "$RUN_OV/results.jsonl" 2> /dev/null) args '$(cat "$T/shutdown-args")'"
		done
		rm -f "$T/shutdown-stub-suid"
	fi
	[ ! -s "$SENT2/hits" ] && ok "G3 refusal never reaches the substituted real-path sentinel" || no "G3 refusal reached the substituted real-path sentinel"

	# G5/M1: replacing the variable call with a bare command must hit the PATH sentinel.
	RC_M1=$T/rc-m1-bare
	sed 's/^\([[:space:]]*\)"\$nvidia_native_tools_testboot_shutdown" -r /\1shutdown -r /' "$KIT/nvidia_native_tools_testboot" > "$RC_M1"
	# F11: the bare-call mutant runs only when the PATH sentinel is first and the real shutdown cannot be found before it
	_m1_path=$S:$PATH
	if [ "${PATH%%:*}" != "$SENT" ] || [ ! -x "$SENT/shutdown" ] || [ -e "$S/shutdown" ] || [ "$(PATH=$_m1_path command -v shutdown)" != "$SENT/shutdown" ]; then
		no "F11 the PATH sentinel is not first with an executable shutdown: mutant M1 is not run"
	elif cmp -s "$KIT/nvidia_native_tools_testboot" "$RC_M1" || ! sh -n "$RC_M1"; then
		no "control: mutant M1 was not made as a distinct valid shell copy"
	else
		ok "F11 the PATH sentinel is first and holds an executable shutdown before mutant M1 runs"
		: > "$SENT/hits"
		RC_SCRIPT=$RC_M1
		RUN_M1=$(rcrun "$T/work-m1" "$T/copyout-m1" "$T/return")
		unset RC_SCRIPT
		reap_stub_children
		if grep -q '^REACHED .*shutdown -r ' "$SENT/hits"; then
			ok "control: mutant M1 is seen"
		else
			no "control: mutant M1 is not seen"
		fi
		mv "$SENT/hits" "$T/mutant-M1.hits"
	fi

	# G5/M2: the same sentinel-only copy with its refusal block disabled must hit the second sentinel.
	RC_M2=$T/rc-m2-no-guard
	sed 's/if ! deadman_allowed; then/if false; then/' "$RC_G3" > "$RC_M2"
	if cmp -s "$RC_G3" "$RC_M2" || ! sh -n "$RC_M2"; then
		no "control: mutant M2 was not made as a distinct valid shell copy"
	else
		: > "$SENT2/hits"
		RC_SCRIPT=$RC_M2; RC_UNSET_SHUTDOWN=1
		RUN_M2=$(rcrun "$T/work-m2" "$T/copyout-m2" "$T/return")
		unset RC_SCRIPT RC_UNSET_SHUTDOWN
		reap_stub_children
		if grep -q '^REAL REACHED -r ' "$SENT2/hits"; then
			ok "control: mutant M2 is seen"
		else
			no "control: mutant M2 is not seen"
		fi
		mv "$SENT2/hits" "$T/mutant-M2.hits"
	fi

	# G5/M3: a planted pattern kill makes the same G4 static contract fail.  This copy is never run.
	RC_M3=$T/rc-m3-pattern-cancel
	sed '/^deadman_cancel()$/a\
\	pkill -f "nvidia_native_tools_testboot dead-man" > /dev/null 2>\&1 || :' "$KIT/nvidia_native_tools_testboot" > "$RC_M3"
	if cmp -s "$KIT/nvidia_native_tools_testboot" "$RC_M3"; then
		no "control: mutant M3 does not differ from the original"
	elif guard_static "$RC_M3" "$T/m3-static.out"; then
		no "control: mutant M3 survived G4"
	elif [ "$(cat "$T/m3-static.out")" = "pgrep/pkill remains" ]; then
		ok "control: mutant M3 is seen (G4 fails for the pkill rule only)"
	else
		no "control: mutant M3 failed G4 for another reason too: $(tr '\n' ';' < "$T/m3-static.out")"
	fi

	# G5/M4: the call rewritten as a bare call after "if !" is seen by the bare-call detector (and only that rule).  Never run.
	RC_M4=$T/rc-m4-if-bare
	sed 's/^\([[:space:]]*\)"\$nvidia_native_tools_testboot_shutdown" -r .*$/\1if ! shutdown -r "+$N" "m"; then :; fi/' "$KIT/nvidia_native_tools_testboot" > "$RC_M4"
	if cmp -s "$KIT/nvidia_native_tools_testboot" "$RC_M4"; then
		no "control: mutant M4 does not differ from the original"
	elif bare_shutdown "$KIT/nvidia_native_tools_testboot"; then
		no "control: the bare-call detector fires on the real rc script"
	elif bare_shutdown "$RC_M4"; then
		ok "control: mutant M4 is seen"
	else
		no "control: mutant M4 is not seen by the bare-call detector"
	fi

	# G1 (fix 3): quoted and evaluated calls are seen; the allowlisted lines, comments and row/echo/printf messages are not.  Never run.
	RC_M6=$T/rc-m6-sh-c
	{ cat "$KIT/nvidia_native_tools_testboot"; printf '%s\n' 'sh -c "shutdown -r now"'; } > "$RC_M6"
	RC_M7=$T/rc-m7-eval
	{ cat "$KIT/nvidia_native_tools_testboot"; printf '%s\n' "eval 'shutdown -r now'"; } > "$RC_M7"
	for _mm in M6:$RC_M6 M7:$RC_M7; do
		_mn=${_mm%%:*}; _mf=${_mm#*:}
		if cmp -s "$KIT/nvidia_native_tools_testboot" "$_mf"; then
			no "control: mutant $_mn does not differ from the original"
		elif bare_shutdown "$_mf" && [ "$(bare_shutdown_lines "$_mf" | wc -l | tr -d ' ')" = 1 ]; then
			ok "control: mutant $_mn is seen (only the planted line is reported)"
		else
			no "control: mutant $_mn is not seen by the bare-call detector: '$(bare_shutdown_lines "$_mf")'"
		fi
	done
	RC_CLEAN=$T/rc-clean-words
	{
		cat "$KIT/nvidia_native_tools_testboot"
		printf '%s\n' '# a comment: shutdown -r now, then if ! shutdown -r +1' \
		    'row deadman fail "message with shutdown -r now and sh -c shutdown in it"' \
		    'echo "shutdown -r now" >&2' \
		    "printf '%s\\n' 'eval shutdown -r now'"
	} > "$RC_CLEAN"
	if cmp -s "$KIT/nvidia_native_tools_testboot" "$RC_CLEAN"; then
		no "control: the clean-words copy does not differ from the original"
	elif bare_shutdown "$RC_CLEAN"; then
		no "control: the detector flags comments, allowlisted lines or row/echo/printf messages: '$(bare_shutdown_lines "$RC_CLEAN")'"
	else
		ok "control: comments, the allowlisted lines and row/echo/printf messages that hold the word shutdown are not flagged"
	fi

# --- the uvm rows (Track #2362, #2363): a native nvidia-uvm.ko staged by make-be.sh -u and -t is loaded after nvidia.ko,
# its three rows run, and it is unloaded again --------------------------------------------------------------------
mkuvm() {	# mkuvm <dir> <nvidia-uvm.ko to stage>: the three uvm-bsd programs as FreeBSD ELF stand-ins, and the hash list
	rm -rf "$1"; mkdir -p "$1/src"
	cat > "$1/src/ioctl.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(void) {
	const char *m = getenv("FAKE_UVM");
	if (m != NULL && strcmp(m, "ioctl-hang") == 0) sleep(60);
	if (m != NULL && strcmp(m, "ioctl-fail") == 0) { puts("FAIL ioctl.c:1: a check failed"); puts("uvm_ioctl_test: 3 passed, 1 failed"); return 1; }
	puts("uvm_ioctl_test: 7 passed, 0 failed");
	return 0;
}
EOF
	cat > "$1/src/probe.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
	const char *m = getenv("FAKE_UVM");
	int i;
	printf("{\"args\":\"");
	for (i = 1; i < argc; i++) printf("%s ", argv[i]);
	puts("\"}");
	puts("{\"row\":\"stranger\",\"ok\":true,\"expected\":\"refused\",\"refusal\":true}");
	if (m == NULL || strcmp(m, "probe-nopos") != 0)
		puts("{\"row\":\"owner\",\"ok\":true,\"expected\":\"not refused\",\"refusal\":false}");
	if (m != NULL && strcmp(m, "probe-notok") == 0) puts("{\"row\":\"x\",\"ok\":false}");
	puts("{\"summary\":true}");
	return 0;
}
EOF
	cat > "$1/src/race.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv) {
	const char *m = getenv("FAKE_UVM");
	int n, i;
	printf("{\"args\":\"");
	for (i = 1; i < argc; i++) printf("%s ", argv[i]);
	puts("\"}");
	if (m != NULL && strcmp(m, "race-hang") == 0) sleep(60);
	for (n = 1; n <= 5; n++)
		printf("{\"schema\":\"uvm-owner-race/1\",\"loop\":%d,\"what\":\"w%d\",\"iterations_a\":10,\"iterations_b\":10,\"open_failed\":0,\"failed\":false,\"vacuous\":%s}\n",
		    n, n, (m != NULL && strcmp(m, "race-vacuous") == 0 && n == 3) ? "true" : "false");
	return 0;
}
EOF
	cc -o "$1/uvm_ioctl_test" "$1/src/ioctl.c" && cc -o "$1/uvm_owner_probe" "$1/src/probe.c" && cc -o "$1/uvm_owner_race" "$1/src/race.c" || return 1
	rm -rf "$1/src"
	: > "$1/SHA256.txt"
	for _uf in uvm_ioctl_test uvm_owner_probe uvm_owner_race; do printf 'SHA256 (%s) = %s\n' "$_uf" "$(sha256 -q "$1/$_uf")" >> "$1/SHA256.txt"; done
	if [ -n "${2:-}" ]; then cp "$2" "$1/nvidia-uvm.ko"; chmod u+w "$1/nvidia-uvm.ko"; printf 'SHA256 (nvidia-uvm.ko) = %s\n' "$(sha256 -q "$1/nvidia-uvm.ko")" >> "$1/SHA256.txt"; fi
}
