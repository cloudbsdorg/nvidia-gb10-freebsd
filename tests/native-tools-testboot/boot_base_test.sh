#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# What the kit does with the two things the normal boot environment of an Altra host brings: an rc.conf.d/kld that appends
# nmdm to the kld_list, and a loader.conf that already selects its own kernel.  usage: sh boot_base_test.sh TMPDIR
set -eu
kit=$(dirname "$0")
T=$(mktemp -d "$1/bootbase.XXXXXXXX")
trap 'rm -rf "$T"' EXIT
fails=0
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got '$2', wanted '$3'"; fails=$((fails + 1)); fi; }
verdict() { # guard.sh FILE: pass or fail of guard_kld_fragment
	( . "$1"; guard_kld_fragment "$2" 2> /dev/null | cut -d' ' -f1 || :)
}
frag() { printf '%s\n' "$2" > "$T/$1"; }
frag append 'kld_list="${kld_list} nmdm"'
frag none '# nothing here'
frag replace 'kld_list="amdgpu"'
frag replace_ok 'kld_list="nmdm"'
frag drm 'kld_list="${kld_list} /boot/modules/amdgpu.ko"'
frag nv 'kld_list="${kld_list} nvidia"'
frag lin 'kld_list="${kld_list} linux64"'
frag exp_nmdm 'export kld_list="${kld_list} nmdm"'
frag exp_amd 'export kld_list="${kld_list} amdgpu"'
frag exp_replace 'export kld_list="amdgpu"'
frag exp_chain 'export kld_list="${kld_list} nmdm"; kld_list=nmdm'
frag unset_it "$(printf 'kld_list="${kld_list} nmdm"\nunset kld_list')"
frag expand "$(printf 'x=amdgpu\nkld_list="${kld_list} $x"')"
frag backquote 'kld_list="${kld_list} `echo amdgpu`"'
frag empty 'kld_list='
frag empty_dq 'kld_list=""'
frag empty_sq "kld_list=''"
frag blank 'kld_list=" "'
frag exp_empty 'export kld_list='
frag unset_only 'unset kld_list'
frag unset_v "$(printf '# the base clears it\nunset -v kld_list')"
frag append_plain 'kld_list=${kld_list}\ nmdm'
G=$kit/guard.sh
check "a kld file that appends nmdm stays" "$(verdict "$G" "$T/append")" pass
check "a kld file without kld_list stays" "$(verdict "$G" "$T/none")" pass
check "a kld file that replaces the list is refused" "$(verdict "$G" "$T/replace_ok")" fail
check "a kld file that replaces the list with amdgpu is refused" "$(verdict "$G" "$T/replace")" fail
check "a kld file that appends amdgpu by path is refused" "$(verdict "$G" "$T/drm")" fail
check "a kld file that appends nvidia is refused" "$(verdict "$G" "$T/nv")" fail
check "a kld file that appends linux64 is refused" "$(verdict "$G" "$T/lin")" fail
check "an exported append of nmdm stays" "$(verdict "$G" "$T/exp_nmdm")" pass
check "an exported append of amdgpu is refused" "$(verdict "$G" "$T/exp_amd")" fail
check "an exported replacement of the list is refused" "$(verdict "$G" "$T/exp_replace")" fail
check "an exported append followed by a replacement is refused" "$(verdict "$G" "$T/exp_chain")" fail
check "an append followed by unset is refused" "$(verdict "$G" "$T/unset_it")" fail
check "an empty assignment clears the list and is refused" "$(verdict "$G" "$T/empty")" fail
check "an empty assignment in double quotes is refused" "$(verdict "$G" "$T/empty_dq")" fail
check "an empty assignment in single quotes is refused" "$(verdict "$G" "$T/empty_sq")" fail
check "a blank assignment is refused" "$(verdict "$G" "$T/blank")" fail
check "an exported empty assignment is refused" "$(verdict "$G" "$T/exp_empty")" fail
check "an unset alone is refused" "$(verdict "$G" "$T/unset_only")" fail
check "an unset with an option after a comment is refused" "$(verdict "$G" "$T/unset_v")" fail
check "an append through a variable is refused: the guard cannot read it" "$(verdict "$G" "$T/expand")" fail
check "an append through a command substitution is refused" "$(verdict "$G" "$T/backquote")" fail

options() { # boot-safety.sh: the options of a kernel configuration, on one line
	printf '%s\n' "$2" > "$T/kernel.conf"
	( . "$1"; boot_kernel_options "$T/kernel.conf" | tr '\n' ' ' )
}
B=$kit/boot-safety.sh
check "one option on a line" "$(options "$B" 'options KDB')" 'KDB '
check "several options on one line" "$(options "$B" 'options KDB KDB_UNATTENDED SW_WATCHDOG')" 'KDB KDB_UNATTENDED SW_WATCHDOG '
check "options joined by commas" "$(options "$B" 'options KDB,KDB_UNATTENDED, SW_WATCHDOG')" 'KDB KDB_UNATTENDED SW_WATCHDOG '
check "a line that is no options line is not read" "$(options "$B" 'device pci')" ''

drop() { # guard.sh: the loader files after guard_drop_kernel_lines
	mkdir -p "$T/d"; printf 'kernel="kernel.rx7600"\nzfs_load="YES"\n' > "$T/d/loader.conf"; printf 'kern.maxfiles="1"\n' > "$T/d/untouched.conf"
	printf '  kernel = "kernel.other"\n' > "$T/d/frag.conf"
	( . "$1"; guard_drop_kernel_lines "$T/d/loader.conf" "$T/d/untouched.conf" "$T/d/frag.conf" "$T/d/missing.conf" > "$T/d/changed" )
	echo "$(grep -c 'kernel[[:space:]]*=' "$T/d/loader.conf" "$T/d/frag.conf" "$T/d/untouched.conf" | tr '\n' ' ' | sed "s|$T/d/||g") $(cat "$T/d/loader.conf" "$T/d/untouched.conf" | tr '\n' ' ') changed=$(wc -l < "$T/d/changed" | tr -d ' ')"
}
check "kernel= lines are removed from the files that hold one, other lines stay, a missing file is skipped" "$(drop "$G")" 'loader.conf:0 frag.conf:0 untouched.conf:0  zfs_load="YES" kern.maxfiles="1"  changed=2'

# planted faults: a guard that accepts every fragment, and one that drops nothing, must turn the checks red
sed 's|^guard_kld_fragment()$|guard_kld_fragment_real()|' "$G" > "$T/mut1.sh"; printf 'guard_kld_fragment() { echo "pass $1 (planted)"; return 0; }\n' >> "$T/mut1.sh"
[ "$(verdict "$T/mut1.sh" "$T/replace")" = pass ] && echo "ok   the planted fault (accept every kld file) is seen" || { echo "FAIL the planted fault was not seen"; fails=$((fails + 1)); }
sed 's|^guard_drop_kernel_lines()$|guard_drop_kernel_lines_real()|' "$G" > "$T/mut2.sh"; printf 'guard_drop_kernel_lines() { return 0; }\n' >> "$T/mut2.sh"
[ "$(drop "$T/mut2.sh")" != 'loader.conf:0 frag.conf:0 untouched.conf:0  zfs_load="YES" kern.maxfiles="1"  changed=2' ] && echo "ok   the planted fault (drop nothing) is seen" || { echo "FAIL the planted fault was not seen"; fails=$((fails + 1)); }
[ "$fails" -eq 0 ]
