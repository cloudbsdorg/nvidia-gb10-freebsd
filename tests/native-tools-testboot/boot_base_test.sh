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
frag prefix_empty 'KEEP=1 kld_list='
frag and_unset 'true && unset kld_list'
frag unset_quoted "unset kld'_list'"
frag by_name "$(printf 'n=kld\neval "${n}_list=nmdm"')"
frag by_var "$(printf 'v=kld_list\neval "$v="')"
frag by_indirect "$(printf 'v=kld_list\nread_it() { eval "$1=amdgpu"; }\nread_it $v')"
frag fn_clear "$(printf 'f() { kld_list=; }\nf')"
frag prints "$(printf 'kld_list="${kld_list} nmdm"\necho hello')"
frag errs "$(printf 'kld_list="${kld_list} nmdm"\nfalse')"
frag exits "$(printf 'kld_list=\nexit 0')"
frag external "$(printf 'kld_list="${kld_list} nmdm"\nfetch http://invalid.example/x')"
frag abs_print "$(printf 'kld_list="${kld_list} nmdm"\n/bin/echo hello')"
frag abs_touch "$(printf 'kld_list="${kld_list} nmdm"\n/usr/bin/touch %s/abs-marker' "$T")"
frag hangs "$(printf 'kld_list="${kld_list} nmdm"\nwhile :; do :; done')"
frag sub_keep 'kld_list="${kld_list} nmdm"'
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
check "KEEP=1 kld_list= (a prefix before the assignment) is refused" "$(verdict "$G" "$T/prefix_empty")" fail
check "true && unset kld_list is refused" "$(verdict "$G" "$T/and_unset")" fail
check "unset with a quoted name is refused" "$(verdict "$G" "$T/unset_quoted")" fail
check "a list set through another variable's name (eval) is refused" "$(verdict "$G" "$T/by_name")" fail
check "a list emptied through a variable that holds its name is refused" "$(verdict "$G" "$T/by_var")" fail
check "a list replaced through a function and a variable is refused" "$(verdict "$G" "$T/by_indirect")" fail
check "a list emptied in a function is refused" "$(verdict "$G" "$T/fn_clear")" fail
check "a fragment that prints something is refused" "$(verdict "$G" "$T/prints")" fail
check "a fragment that ends with an error is refused" "$(verdict "$G" "$T/errs")" fail
check "a fragment that leaves the shell early is refused" "$(verdict "$G" "$T/exits")" fail
check "a fragment that runs a program is refused (no tool is on its path)" "$(verdict "$G" "$T/external")" fail
# PATH is /nonexistent, so only a program named without a directory is stopped.  One named by its absolute path is
# found: what it prints is refused like any print, what it does quietly is not seen (guard_kld_eval says what limits it:
# the user, nobody under root; here the unprivileged caller, which is only the test's case).
check "a fragment that runs a program by its absolute path and prints is refused" "$(verdict "$G" "$T/abs_print")" fail
rm -f "$T/abs-marker"
check "a fragment that runs a program by its absolute path quietly is not stopped by the path" "$(verdict "$G" "$T/abs_touch")" pass
if [ "$(id -u)" != 0 ]; then
	check "that program ran, as the user of the test" "$([ -f "$T/abs-marker" ] && echo ran || echo not)" ran
fi
rm -f "$T/abs-marker"
check "a file that is named relative to the directory of the caller is refused (the evaluation starts elsewhere)" "$(GA=$(cd "$kit" && pwd)/guard.sh; cd "$T" && verdict "$GA" append)" fail
check "a fragment that never ends is refused at the time limit" "$(GUARD_KLD_TIMEOUT=1 verdict "$G" "$T/hangs")" fail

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
