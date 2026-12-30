#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# testboot payload "llama-native", boot side.  testboot_run sources this file and calls
# payload_steps() (required) and payload_record().  It sets no shell option of its own, and
# payload_steps() returns 0 even when a row failed: a row that could not run is a recorded
# failure, never a skipped success.
#
# Rows: host, no-linux-module, no-linux-sysctl, no-linux-base, no-linux-rc, device,
# nvidia-load, model, cuda-native, vulkan-native, comparison.
#
# From the recorder: OUT (this run's results), DATA (what prefetch staged, with opts), PAYLOAD,
# TB_ROOTFS (empty in a real boot; a test's fake root otherwise), step and running.
#
# Everything the run reads is in DATA: the scripts, the model file, both builds, our CUDA
# libraries, the NVRM library, the PTX compiler and the module.  A thing prefetch could not stage
# is a failed row that carries the reason opts recorded; a thing that was not named is the boot's
# own, exactly as it is on the host.  Everything written is under OUT or under the declared write
# prefix /var/db/llama-native-testboot/.  One module is loaded (the kit's nvidia.ko) and nothing is
# unloaded: going back to the safe boot environment is the recorder's business.

llama_opt() { # llama_opt KEY: the value prefetch recorded for KEY; empty when there is none
	sed -n "s/^$1=//p" "$DATA/opts" 2> /dev/null | tail -1
}

llama_path() { # llama_path KEY: where the thing KEY names is in the kit; empty when it was not staged
	_lp_v=$(llama_opt "$1")
	[ -z "$_lp_v" ] || printf '%s\n' "$DATA/$_lp_v"
}

# llama_inputs_lost: the inputs of the cuda-native run that were named (-D cudalib, nvrm_library, ptx_compiler) and are not
# in the kit, each with what prefetch said; empty when every named input is there.  An input that was never named is
# not lost: the runner searches for it (llama_inputs_unnamed says which).
# llama_tree_escapes DIR ROOT: the first thing under the directory DIR that is not the kit's: a link whose target is not beneath ROOT
# (ROOT is resolved), or a directory on another file system than DIR (a mount in the kit); empty when everything is beneath ROOT.
llama_tree_escapes() {
	[ -d "$1" ] || return 0
	_lte_dev=$(stat -f %d "$1" 2> /dev/null) || { printf '%s (cannot be read)' "$1"; return 0; }
	find "$1" \( -type l -o -type d \) 2> /dev/null | while IFS= read -r _lte_p; do
		if [ -L "$_lte_p" ]; then
			_lte_r=$(realpath "$_lte_p" 2> /dev/null) || _lte_r=
			case $_lte_r in "$2"/*) ;; *) printf '%s' "$_lte_p"; break ;; esac
		elif [ "$(stat -f %d "$_lte_p" 2> /dev/null)" != "$_lte_dev" ]; then
			printf '%s' "$_lte_p"
			break
		fi
	done
}

llama_inputs_lost() {
	_il_root=$(realpath "$DATA" 2> /dev/null) || _il_root=
	# an options file that cannot be read says nothing named: that is a failure, not "nothing was named"
	if [ ! -r "$DATA/opts" ]; then
		printf 'options: %s/opts cannot be read; ' "$DATA"
		return 0
	fi
	for _il_k in cudalib nvrm_library ptx_compiler; do
		_il_v=$(llama_opt "$_il_k")
		_il_w=$(llama_opt "${_il_k}_why")
		if [ -z "$_il_v" ]; then
			case $_il_w in ''|'none was named'*) ;; *) printf '%s: %s; ' "$_il_k" "$_il_w" ;; esac
		elif [ ! -e "$DATA/$_il_v" ]; then
			printf '%s: %s is not in the kit%s; ' "$_il_k" "$_il_v" "${_il_w:+ ($_il_w)}"
		else
			# the path must stay beneath the kit once every ".." and every link is resolved: a name that reaches out
			# of it is a library of the host, which is the thing this check keeps out
			_il_real=$(realpath "$DATA/$_il_v" 2> /dev/null) || _il_real=
			case $_il_real in
			"$_il_root"/*)
				_il_esc=$(llama_tree_escapes "$_il_real" "$_il_root")
				[ -z "$_il_esc" ] || printf '%s: %s holds %s, which is not the kit'"'"'s%s; ' "$_il_k" "$_il_v" "$_il_esc" "${_il_w:+ ($_il_w)}"
				;;
			*) printf '%s: %s is outside the kit%s; ' "$_il_k" "$_il_v" "${_il_w:+ ($_il_w)}" ;;
			esac
		fi
	done
}

# llama_inputs_unnamed: the inputs of the cuda-native run nobody named, so the runner finds them where it looks
llama_inputs_unnamed() {
	for _iu_k in cudalib nvrm_library ptx_compiler; do
		[ -n "$(llama_opt "$_iu_k")" ] || printf '%s ' "$_iu_k"
	done
}

llama_avg_ts() { # llama_avg_ts JSON: the avg_ts of the first result in a llama-bench JSON file
	tr -d ' \t\r' < "$1" 2> /dev/null | grep -o '"avg_ts":[0-9][0-9.]*' | head -1 | cut -d: -f2
}

# llama_rc_files ROOT: every rc configuration file of the system rooted at ROOT, in the order rc(8) reads them
llama_rc_files() {
	for _lrf in "$1/etc/rc.conf" "$1/etc/rc.conf.local" "$1/usr/local/etc/rc.conf" \
	    "$1/usr/local/etc/rc.conf.local" "$1"/etc/rc.conf.d/* "$1"/usr/local/etc/rc.conf.d/*; do
		if [ -f "$_lrf" ]; then printf '%s\n' "$_lrf"; fi
	done
	return 0
}

# llama_rc_why ROOT: sets LLAMA_RC_WHY to what is wrong with the two helpers of ROOT, or to nothing.
# Every line of every rc file that mentions linux_enable or box64_enable has to assign it NO, and
# each of the two has to be assigned somewhere.  Which file is read last does not matter: a later NO
# cannot undo an earlier YES.  prefetch.sh carries the same rule for its stage and precheck hooks;
# the kit stages only payload.conf and run.sh, so the row and the hooks cannot share one file.
llama_rc_why() {
	LLAMA_RC_WHY=
	_lrw_linux=
	_lrw_box64=
	while IFS= read -r _lrw_f; do
		[ -n "$_lrw_f" ] || continue
		_lrw_n=0
		while IFS= read -r _lrw_line || [ -n "$_lrw_line" ]; do
			_lrw_n=$((_lrw_n + 1))
			_lrw_s=$(printf '%s\n' "$_lrw_line" | sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*#.*$//' -e 's/[[:space:]]*$//')
			for _lrw_v in linux_enable box64_enable; do
				case $_lrw_s in
				*"$_lrw_v"*) ;;
				*) continue ;;
				esac
				case $_lrw_s in
				"$_lrw_v"=NO | "$_lrw_v"='"NO"')
					if [ "$_lrw_v" = linux_enable ]; then _lrw_linux=yes; else _lrw_box64=yes; fi
					;;
				"$_lrw_v"=*)
					LLAMA_RC_WHY="$LLAMA_RC_WHY; ${_lrw_f#$1}:$_lrw_n sets $_lrw_v to '$_lrw_s' and it has to be NO"
					;;
				*)
					LLAMA_RC_WHY="$LLAMA_RC_WHY; ${_lrw_f#$1}:$_lrw_n mentions $_lrw_v in a way this payload cannot read as NO: '$_lrw_s'"
					;;
				esac
			done
		done < "$_lrw_f"
	done <<EOF
$(llama_rc_files "$1")
EOF
	[ -n "$_lrw_linux" ] || LLAMA_RC_WHY="$LLAMA_RC_WHY; no rc file assigns linux_enable"
	[ -n "$_lrw_box64" ] || LLAMA_RC_WHY="$LLAMA_RC_WHY; no rc file assigns box64_enable"
}

# llama_bench BACKEND KEY: one bench-report run of the build KEY names, in a directory of its own
llama_bench() {
	_lb_b=$1
	_lb_o=$OUT/$_lb_b
	# an options file that cannot be read says "nothing named" to every lookup below: that is a failure, never an empty answer
	if [ ! -r "$DATA/opts" ]; then
		step "$_lb_b" fail "the options of the kit ($DATA/opts) cannot be read"
		return 0
	fi
	_lb_ll=$(llama_path "$2")
	if [ -z "$_lb_ll" ]; then
		step "$_lb_b" fail "no native build is in the kit: $(llama_opt "$2_why")"
		return 0
	fi
	if [ ! -d "$_lb_ll" ]; then
		step "$_lb_b" fail "the build directory $_lb_ll is not in the kit"
		return 0
	fi
	if ! mkdir -p "$_lb_o"; then
		step "$_lb_b" fail "cannot make $_lb_o"
		return 0
	fi
	_lb_host=
	if [ "$_lb_b" = cuda-native ]; then
		_lb_lost=$(llama_inputs_lost)
		if [ -n "$_lb_lost" ]; then
			step "$_lb_b" fail "an input of this run did not reach the kit, so a run could pass on the libraries of the host: $_lb_lost"
			return 0
		fi
		_lb_host=$(llama_inputs_unnamed)
	fi
	(
		cd "$_lb_o" || exit 97
		LL=$_lb_ll; export LL
		MODELS=$(llama_path models); export MODELS
		ONLY=$(llama_opt only); export ONLY
		if [ "$_lb_b" = cuda-native ]; then
			[ -z "$(llama_opt cudalib)" ] || { CUDA_NATIVE_LIBDIR=$(llama_path cudalib); export CUDA_NATIVE_LIBDIR; }
			[ -z "$(llama_opt nvrm_library)" ] || { CUDA_NATIVE_NVRM_LIBRARY=$(llama_path nvrm_library); export CUDA_NATIVE_NVRM_LIBRARY; }
			[ -z "$(llama_opt ptx_compiler)" ] || { CUDA_NATIVE_PTX_COMPILER=$(llama_path ptx_compiler); export CUDA_NATIVE_PTX_COMPILER; }
		fi
		sh "$DATA/scripts/bench-report.sh" "$_lb_b" "$_lb_o"
	) > "$_lb_o/bench.out" 2> "$_lb_o/bench.err"
	_lb_rc=$?
	_lb_j=$_lb_o/$_lb_b-$(llama_opt model_name).json
	if [ "$_lb_rc" -ne 0 ]; then
		step "$_lb_b" fail "bench-report $_lb_b exited $_lb_rc: $(tail -2 "$_lb_o/bench.err" 2> /dev/null | tr '\n' ' ')" "$_lb_o/bench.err"
	elif [ ! -f "$_lb_j" ]; then
		step "$_lb_b" fail "bench-report $_lb_b left no result for $(llama_opt model_name) at $_lb_j" "$_lb_o/bench.err"
	elif [ -z "$(llama_avg_ts "$_lb_j")" ]; then
		step "$_lb_b" fail "the result $_lb_j holds no avg_ts to report" "$_lb_j" "$_lb_o/bench.err"
	else
		step "$_lb_b" pass "$(llama_opt model_name): $(llama_avg_ts "$_lb_j") tokens/s (avg_ts)${_lb_host:+ [not named, found by the runner: ${_lb_host% }]}" "$_lb_j" "$_lb_o/bench.err"
	fi
	return 0
}

payload_steps() {
	_root=${TB_ROOTFS:-}
	mkdir -p "$OUT" 2> /dev/null
	_kldstat_rc=0
	kldstat > "$OUT/host-kldstat.txt" 2>&1 || _kldstat_rc=$?
	pciconf -lv > "$OUT/host-pci.txt" 2>&1 || :
	{
		uname -a
		sysctl -n hw.ncpu hw.model 2> /dev/null
	} > "$OUT/host.txt" 2>&1 || :
	_ostype=$(sysctl -n kern.ostype 2> /dev/null || :)
	_ncpu=$(sysctl -n hw.ncpu 2> /dev/null || :)
	if [ -n "$_ostype" ]; then
		step host info "$_ostype $(uname -r), $_ncpu CPUs" "$OUT/host.txt"
	else
		step host fail "sysctl cannot say what this system is (kern.ostype)" "$OUT/host.txt"
	fi

	# nothing of Linux in this boot: no module, no sysctl, no base, and both helpers switched off
	if [ "$_kldstat_rc" -ne 0 ]; then
		step no-linux-module fail "kldstat could not list the loaded modules: $(tail -1 "$OUT/host-kldstat.txt" 2> /dev/null)" "$OUT/host-kldstat.txt"
	else
		_loaded=
		for _m in linux linux64 linux_common linuxulator linprocfs linsysfs; do
			if awk -v n="$_m" '{ b = $NF; sub(/\.ko$/, "", b); if (b == n) f = 1 } END { exit !f }' "$OUT/host-kldstat.txt"; then
				_loaded="$_loaded $_m"
			fi
		done
		if [ -z "$_loaded" ]; then
			step no-linux-module pass "no Linux kernel module is loaded" "$OUT/host-kldstat.txt"
		else
			step no-linux-module fail "Linux kernel modules are loaded:$_loaded" "$OUT/host-kldstat.txt"
		fi
	fi
	if _v=$(sysctl -n compat.linux.osrelease 2> "$OUT/linux-sysctl.err"); then
		step no-linux-sysctl fail "the Linuxulator sysctl answers: compat.linux.osrelease=$_v" "$OUT/linux-sysctl.err"
	elif grep -q 'unknown oid' "$OUT/linux-sysctl.err" 2> /dev/null; then
		step no-linux-sysctl pass "compat.linux.osrelease does not answer" "$OUT/linux-sysctl.err"
	else
		step no-linux-sysctl fail "compat.linux.osrelease could not be read: $(tail -1 "$OUT/linux-sysctl.err" 2> /dev/null)" "$OUT/linux-sysctl.err"
	fi
	if [ -e "$_root/compat/linux" ]; then
		step no-linux-base fail "the Linux base is still in the boot at $_root/compat/linux"
	else
		step no-linux-base pass "there is no Linux base at $_root/compat/linux"
	fi
	llama_rc_why "$_root"
	if [ -z "$LLAMA_RC_WHY" ]; then
		step no-linux-rc pass "linux_enable and box64_enable are NO in every rc file"
	else
		step no-linux-rc fail "the rc files do not switch both helpers off$LLAMA_RC_WHY"
	fi

	# the card, by vendor and device id: never by slot
	_slot=$(awk '/ vendor=0x10de device=0x2d04/ { print $1; exit }' "$OUT/host-pci.txt" || :)
	if [ -n "$_slot" ]; then
		_name=$(awk -v s="$_slot" '$1 == s { w = 1; next } w && $1 == "device" { print; exit }' "$OUT/host-pci.txt" |
		    sed -e "s/^[^']*'//" -e "s/'.*//")
		step device pass "$_slot $_name" "$OUT/host-pci.txt"
	else
		step device fail "no device with vendor 0x10de and device 0x2d04 in pciconf -lv" "$OUT/host-pci.txt"
	fi

	# the native module: announced as running first, so a hang or a panic leaves the row behind
	_ko=$DATA/module/nvidia.ko
	if [ "$(llama_opt module)" != staged ]; then
		step nvidia-load fail "no module was staged for this boot: $(llama_opt module_why)"
	elif [ ! -f "$_ko" ]; then
		step nvidia-load fail "the module $_ko is not in the kit"
	else
		running nvidia-load "kldload $_ko"
		if kldload "$_ko" > "$OUT/kldload.txt" 2>&1; then
			kldstat > "$OUT/host-kldstat-after-load.txt" 2>&1 || :
			if [ -e "$_root/dev/nvidiactl" ]; then
				ls -l "$_root/dev/nvidiactl" > "$OUT/nvidiactl.txt" 2>&1 || :
				step nvidia-load pass "nvidia.ko is loaded and $_root/dev/nvidiactl is there" "$OUT/nvidiactl.txt"
			else
				step nvidia-load fail "nvidia.ko is loaded but $_root/dev/nvidiactl is not there" "$OUT/kldload.txt"
			fi
		else
			step nvidia-load fail "kldload $_ko failed: $(tail -2 "$OUT/kldload.txt" 2> /dev/null | tr '\n' ' ')" "$OUT/kldload.txt"
		fi
	fi

	_mn=$(llama_opt model_name)
	_mf=$(llama_path model_file)
	if [ -z "$_mf" ]; then
		step model fail "no model file is in the kit: $(llama_opt model_why)"
	elif [ -f "$_mf" ]; then
		step model pass "$_mn is $_mf ($(du -h "$_mf" 2> /dev/null | cut -f1))"
	else
		step model fail "the model file $_mf is not in the kit"
	fi

	llama_bench cuda-native cuda_build
	llama_bench vulkan-native vulkan_build

	_jc=$OUT/cuda-native/cuda-native-$_mn.json
	_jv=$OUT/vulkan-native/vulkan-native-$_mn.json
	_tc=$(llama_avg_ts "$_jc")
	_tv=$(llama_avg_ts "$_jv")
	if [ -n "$_tc" ] && [ -n "$_tv" ]; then
		printf '%s\n' "model: $_mn" "cuda-native avg_ts: $_tc" "vulkan-native avg_ts: $_tv" > "$OUT/comparison.txt"
		step comparison pass "$_mn: cuda-native $_tc tokens/s, vulkan-native $_tv tokens/s" "$OUT/comparison.txt"
	else
		step comparison fail "nothing to compare: cuda-native ${_tc:-no result}, vulkan-native ${_tv:-no result}"
	fi
	return 0
}

payload_record() {
	_d=${TB_ROOTFS:-}/var/db/llama-native-testboot
	mkdir -p "$_d" 2> /dev/null || return 1
	date -u +%Y-%m-%dT%H:%M:%SZ > "$_d/ran" 2> /dev/null || return 1
	return 0
}
