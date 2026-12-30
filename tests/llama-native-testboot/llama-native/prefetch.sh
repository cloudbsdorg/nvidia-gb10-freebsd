#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# testboot payload "llama-native", host side.  Called by testboot(8):
#   prefetch.sh check             exit 0 when this host and checkout can run the payload; else one message, exit 1
#   prefetch.sh stage MNT         (hook, root) switch the Linuxulator and box64 off in the clone and take the Linux base out of it
#   prefetch.sh precheck MNT      (hook, root) check the mounted clone before anyone reboots into it
#   prefetch.sh prefetch OUTDIR   fill OUTDIR with what the boot needs
# Environment: TB_SRC (a checkout of this repository), TB_TMP (scratch), TB_OPT_models, TB_OPT_only,
# TB_OPT_cuda_build, TB_OPT_vulkan_build, TB_OPT_module, TB_OPT_cudalib, TB_OPT_nvrm_library,
# TB_OPT_ptx_compiler (see payload.conf).  A value cannot contain a space: the kit passes options as words.
# LLAMA_PATH replaces the tool search path (a test run only); as in the native runners, every
# directory on it has to be one only root or the caller can write.
#
# What the boot runs is copied into the kit: the scripts, the model file, both builds' bin
# directories, our CUDA libraries, the NVRM library, the PTX compiler and the module.  opts records
# where each one is inside the kit, and the run and precheck look nowhere else.  A thing that is
# not there is recorded with its reason (KEY is empty and KEY_why says why) and the run's own row
# fails; only a model tag bench-report does not know, a checkout that lacks a script, or a script
# that cannot be copied refuses the arm.  The kit is built in scratch and moved into OUTDIR when
# it is complete, so a refusal leaves OUTDIR as it was.
set -eu
: "${LLAMA_PATH:=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin}"
PATH=$LLAMA_PATH
LC_ALL=C
export PATH LC_ALL

die() { echo "payload llama-native: $1" >&2; exit 1; }

# trusted_path VALUE LABEL: the rule the native runners apply to their tool path: every directory of
# the colon-separated VALUE is one only root or the caller can write.  LABEL says where it came from.
trusted_path() {
	[ -x /usr/bin/stat ] && [ -x /usr/bin/id ] || die "cannot check the tool path: /usr/bin/stat or /usr/bin/id is not there"
	_tp_me=$(/usr/bin/id -u) || die "cannot check the tool path: /usr/bin/id did not answer"
	_tp_rest=$1
	while :; do
		case $_tp_rest in
		*:*) _tp_d=${_tp_rest%%:*}; _tp_rest=${_tp_rest#*:} ;;
		*) _tp_d=$_tp_rest; _tp_rest= ;;
		esac
		[ -n "$_tp_d" ] || die "$2 has an empty part, which would search the current directory"
		[ -d "$_tp_d" ] || die "$2 names $_tp_d, which is not a directory"
		_tp_st=$(/usr/bin/stat -f '%u %Lp' "$_tp_d" 2> /dev/null) || die "cannot read the owner and mode of $_tp_d"
		_tp_uid=${_tp_st%% *}
		_tp_mode=${_tp_st#* }
		if [ "$_tp_uid" != 0 ] && [ "$_tp_uid" != "$_tp_me" ]; then
			die "$2 names $_tp_d, which is owned by uid $_tp_uid and not by root or by you"
		fi
		case $_tp_mode in
		*[2367][0-7]) die "$2 names $_tp_d, which its group can write (mode $_tp_mode)" ;;
		esac
		case $_tp_mode in
		*[2367]) die "$2 names $_tp_d, which anyone can write (mode $_tp_mode)" ;;
		esac
		[ -n "$_tp_rest" ] || break
	done
}
if [ -n "${LLAMA_PATH:-}" ]; then
	trusted_path "$PATH" LLAMA_PATH
else
	trusted_path "$PATH" "the tool path"
fi

# abs_path PATH: PATH as an absolute path.  A relative one is taken from the caller's directory; a
# symbolic link is resolved when PATH is there.
abs_path() {
	case $1 in
	/*) _ap=$1 ;;
	*) _ap=$PWD/$1 ;;
	esac
	if [ -e "$_ap" ] || [ -L "$_ap" ]; then
		realpath "$_ap"
	else
		printf '%s\n' "$_ap"
	fi
}

# no_symlink PATH: PATH, and every directory above it, is a real directory and not a symbolic link
no_symlink() {
	_ns=$1
	case $_ns in
	/*) ;;
	*) return 1 ;;
	esac
	while [ "$_ns" != / ] && [ -n "$_ns" ]; do
		[ ! -L "$_ns" ] || return 1
		_ns=${_ns%/*}
	done
	return 0
}

# mounted_below DIR ROOT: the first mount point that holds DIR or something of it: a mount at DIR, under DIR, or on a directory
# between ROOT (the clone, itself a mount, not counted) and DIR.  The mount table writes a space, a tab, a newline and a backslash
# of a path as \040, \011, \012 and \134: they are decoded before the paths are compared.  A mount table that cannot be read is
# an error (status 1), never an empty answer.
mounted_below() {
	_mb_dir=$(cd "$1" 2> /dev/null && pwd -P) || _mb_dir=$1
	_mb_root=$(cd "$2" 2> /dev/null && pwd -P) || _mb_root=$2
	_mb_table=$(mount -p 2> /dev/null) || return 1
	# the two paths go in through the environment: "awk -v" would process their backslashes as escapes once more
	printf '%s\n' "$_mb_table" | MB_DIR=$_mb_dir MB_ROOT=$_mb_root awk '
	function decode(s,    out, c) {
		out = ""
		while (match(s, /\\[0-7][0-7][0-7]/)) {
			c = substr(s, RSTART + 1, 3)
			out = out substr(s, 1, RSTART - 1) sprintf("%c", substr(c, 1, 1) * 64 + substr(c, 2, 1) * 8 + substr(c, 3, 1))
			s = substr(s, RSTART + RLENGTH)
		}
		return out s
	}
	BEGIN {
		d = ENVIRON["MB_DIR"]
		root = ENVIRON["MB_ROOT"]
		rootp = root == "/" ? "/" : root "/"   # the root as a prefix: "/" stays "/", never "//"
	}
	{
		p = decode($2)
		if (p == d || index(p, d "/") == 1 || (p != root && index(d, p "/") == 1 && index(p, rootp) == 1)) {
			print p
			exit
		}
	}'
}

# write_file PATH TEXT: PATH replaced by TEXT through a scratch file beside it, so that nothing is
# written through a symbolic link and a reader never sees half of it
write_file() {
	[ ! -L "$1" ] || die "$1 is a symbolic link: refusing to write through it"
	_wf_tmp=$(mktemp "${1%/*}/.llama-native.XXXXXXXX") || die "cannot make a scratch file beside $1"
	if printf '%s\n' "$2" > "$_wf_tmp" && chmod 644 "$_wf_tmp" && mv -f "$_wf_tmp" "$1"; then
		:
	else
		rm -f "$_wf_tmp"
		die "cannot write $1"
	fi
}

# rc_files ROOT: every rc configuration file of the system rooted at ROOT, in the order rc(8) reads them
rc_files() {
	for _rf in "$1/etc/rc.conf" "$1/etc/rc.conf.local" "$1/usr/local/etc/rc.conf" \
	    "$1/usr/local/etc/rc.conf.local" "$1"/etc/rc.conf.d/* "$1"/usr/local/etc/rc.conf.d/*; do
		if [ -f "$_rf" ]; then printf '%s\n' "$_rf"; fi
	done
	return 0
}

# rc_why ROOT: sets RC_WHY to what is wrong with the two services of ROOT, or to nothing.  Every line
# of every rc file that mentions linux_enable or box64_enable has to assign it NO, and each of the
# two has to be assigned somewhere (the stage hook's drop-ins).  Which file is read last does not
# matter: a later NO cannot undo an earlier YES.  run.sh carries the same rule for its boot row.
rc_why() {
	RC_WHY=
	_rw_linux=
	_rw_box64=
	while IFS= read -r _rw_f; do
		[ -n "$_rw_f" ] || continue
		_rw_n=0
		while IFS= read -r _rw_line || [ -n "$_rw_line" ]; do
			_rw_n=$((_rw_n + 1))
			_rw_s=$(printf '%s\n' "$_rw_line" | sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*#.*$//' -e 's/[[:space:]]*$//')
			for _rw_v in linux_enable box64_enable; do
				case $_rw_s in
				*"$_rw_v"*) ;;
				*) continue ;;
				esac
				case $_rw_s in
				"$_rw_v"=NO | "$_rw_v"='"NO"')
					if [ "$_rw_v" = linux_enable ]; then _rw_linux=yes; else _rw_box64=yes; fi
					;;
				"$_rw_v"=*)
					RC_WHY="$RC_WHY; ${_rw_f#$1}:$_rw_n sets $_rw_v to '$_rw_s' and it has to be NO"
					;;
				*)
					RC_WHY="$RC_WHY; ${_rw_f#$1}:$_rw_n mentions $_rw_v in a way this payload cannot read as NO: '$_rw_s'"
					;;
				esac
			done
		done < "$_rw_f"
	done <<EOF
$(rc_files "$1")
EOF
	[ -n "$_rw_linux" ] || RC_WHY="$RC_WHY; no rc file of the clone assigns linux_enable"
	[ -n "$_rw_box64" ] || RC_WHY="$RC_WHY; no rc file of the clone assigns box64_enable"
}

# kit_dir SRC DEST and kit_file SRC DEST (prefetch): SRC copied into the kit as DEST.  Each prints
# why it could not be copied, and fails, when it cannot; it prints nothing when it could.
kit_dir() {
	if ! mkdir -p "$stage/$2" 2> /dev/null; then
		echo "could not be made in the kit"
		return 1
	fi
	if ! cp -R "$1/." "$stage/$2/" 2> /dev/null; then
		echo "could not be copied into the kit"
		return 1
	fi
	return 0
}
kit_file() {
	if ! mkdir -p "$stage/${2%/*}" 2> /dev/null; then
		echo "could not be made in the kit"
		return 1
	fi
	if ! cp "$1" "$stage/$2" 2> /dev/null; then
		echo "could not be copied into the kit"
		return 1
	fi
	return 0
}

# resolve KEY VALUE DESTDIR KIND (prefetch): for the thing -D KEY=VALUE names, "ok=<where it is in the
# kit>" or "why=<reason>".  DESTDIR is the directory of the kit it is copied into; KIND is dir or file.
resolve() {
	_rs_key=$1
	_rs_val=$2
	_rs_dest=$3
	_rs_kind=$4
	_rs_why=
	if [ -z "$_rs_val" ]; then
		if [ "$_rs_kind" = dir ]; then
			echo "why=none was named: pass -D $_rs_key=DIR"
		else
			echo "why=none was named: pass -D $_rs_key=FILE"
		fi
		return 0
	fi
	_rs_val=$(abs_path "$_rs_val")
	if [ "$_rs_kind" = dir ]; then
		if [ ! -d "$_rs_val" ]; then
			echo "why=-D $_rs_key=$_rs_val is not a directory"
			return 0
		fi
		_rs_path=$_rs_dest
		if _rs_why=$(kit_dir "$_rs_val" "$_rs_path"); then :; fi
	else
		if [ ! -f "$_rs_val" ]; then
			echo "why=-D $_rs_key=$_rs_val is not a file"
			return 0
		fi
		_rs_path=$_rs_dest/${_rs_val##*/}
		if _rs_why=$(kit_file "$_rs_val" "$_rs_path"); then :; fi
	fi
	if [ -n "$_rs_why" ]; then
		echo "why=-D $_rs_key=$_rs_val $_rs_why"
	else
		echo "ok=$_rs_path"
	fi
	return 0
}

case ${1:-} in
check)
	SRC=${TB_SRC:-}
	[ -n "$SRC" ] || die "-s SRC is needed: a checkout of this repository with scripts/bench-report.sh, the two native runners and scripts/lib/native-runner.sh"
	for f in bench-report.sh run-cuda-native-llama.sh run-vulkan-native-llama.sh lib/native-runner.sh; do
		[ -f "$SRC/scripts/$f" ] || die "$SRC/scripts/$f is not there: -s must name a checkout of this repository"
	done
	echo "llama-native: $SRC has bench-report.sh, both native runners and the helper they source"
	;;

prefetch)
	[ $# -eq 2 ] || die "usage: prefetch.sh prefetch OUTDIR"
	OUTD=$2
	SRC=${TB_SRC:-}
	[ -n "$SRC" ] || die "-s SRC is needed: a checkout of this repository"
	for f in bench-report.sh run-cuda-native-llama.sh run-vulkan-native-llama.sh lib/native-runner.sh; do
		[ -f "$SRC/scripts/$f" ] || die "$SRC/scripts/$f is not there: -s must name a checkout of this repository"
	done
	[ -d "$OUTD" ] || die "$OUTD is not a directory"
	SRC=$(abs_path "$SRC")
	OUTD=$(abs_path "$OUTD")

	# the model row comes from bench-report's own table, so the kit and the run cannot disagree
	only=${TB_OPT_only:-3b}
	table=$(sh "$SRC/scripts/bench-report.sh" --list-models) ||
	    die "cannot read the model table from $SRC/scripts/bench-report.sh --list-models"
	row=
	tags=
	while read -r t n f fa; do
		[ -n "$t" ] || continue
		tags="$tags $t"
		[ "$t" != "$only" ] || row="$n $f"
	done <<EOF
$table
EOF
	[ -n "$row" ] || die "bench-report has no model tag '$only' (it knows:$tags)"
	model_name=${row%% *}
	model_file=${row#* }

	# the kit is built in scratch and moved into OUTDIR when it is complete
	stage=$(mktemp -d "${TB_TMP:-${OUTD%/*}}/llama-native.XXXXXXXX") || die "cannot make a scratch directory"
	trap 'rm -rf "$stage"' EXIT
	trap 'exit 130' INT
	trap 'exit 143' TERM
	mkdir -p "$stage/scripts/lib" || die "cannot make $stage/scripts/lib"
	for f in bench-report.sh run-cuda-native-llama.sh run-vulkan-native-llama.sh; do
		cp "$SRC/scripts/$f" "$stage/scripts/$f" || die "cannot copy $SRC/scripts/$f into the kit"
		chmod 755 "$stage/scripts/$f"
	done
	cp "$SRC/scripts/lib/native-runner.sh" "$stage/scripts/lib/native-runner.sh" ||
	    die "cannot copy $SRC/scripts/lib/native-runner.sh into the kit"
	chmod 644 "$stage/scripts/lib/native-runner.sh"

	models_kit=
	model_file_kit=
	model_why=
	models=$(abs_path "${TB_OPT_models:-$SRC/work/models}")
	if [ ! -d "$models" ]; then
		model_why="the model directory $models is not there (the default is <repo>/work/models; pass -D models=DIR)"
	elif [ ! -f "$models/$model_file" ]; then
		model_why="the model directory $models holds no $model_file (the default is <repo>/work/models; pass -D models=DIR)"
	elif why=$(kit_file "$models/$model_file" "models/$model_file"); then
		models_kit=models
		model_file_kit=models/$model_file
	else
		model_why="$models/$model_file $why"
	fi

	cuda_build=
	cuda_build_why=
	vulkan_build=
	vulkan_build_why=
	cudalib=
	cudalib_why=
	nvrm_library=
	nvrm_library_why=
	ptx_compiler=
	ptx_compiler_why=
	r=$(resolve cuda_build "${TB_OPT_cuda_build:-}" build/cuda dir)
	case $r in ok=*) cuda_build=${r#ok=} ;; *) cuda_build_why=${r#why=} ;; esac
	r=$(resolve vulkan_build "${TB_OPT_vulkan_build:-}" build/vulkan dir)
	case $r in ok=*) vulkan_build=${r#ok=} ;; *) vulkan_build_why=${r#why=} ;; esac
	r=$(resolve cudalib "${TB_OPT_cudalib:-}" lib/cuda dir)
	case $r in ok=*) cudalib=${r#ok=} ;; *) cudalib_why=${r#why=} ;; esac
	r=$(resolve nvrm_library "${TB_OPT_nvrm_library:-}" lib/nvrm file)
	case $r in ok=*) nvrm_library=${r#ok=} ;; *) nvrm_library_why=${r#why=} ;; esac
	r=$(resolve ptx_compiler "${TB_OPT_ptx_compiler:-}" libexec file)
	case $r in ok=*) ptx_compiler=${r#ok=} ;; *) ptx_compiler_why=${r#why=} ;; esac

	module=none
	module_sha256=
	module_why=
	if [ -z "${TB_OPT_module:-}" ]; then
		module_why="none was named: pass -D module=PATH (the module file, or a directory that holds nvidia.ko)"
	else
		mod=$(abs_path "$TB_OPT_module")
		ko=
		if [ -f "$mod" ]; then
			ko=$mod
		elif [ -d "$mod" ] && [ -f "$mod/nvidia.ko" ]; then
			ko=$mod/nvidia.ko
		fi
		if [ -z "$ko" ]; then
			module_why="-D module=$mod is neither a file nor a directory that holds nvidia.ko"
		elif mkdir -p "$stage/module" 2> /dev/null && cp "$ko" "$stage/module/nvidia.ko" 2> /dev/null; then
			module=staged
			module_sha256=$(sha256 -q "$stage/module/nvidia.ko")
		else
			rm -rf "$stage/module"
			module_why="-D module=$mod could not be copied into the kit"
		fi
	fi

	{
		printf 'models=%s\n' "$models_kit"
		printf 'only=%s\n' "$only"
		printf 'model_name=%s\n' "$model_name"
		printf 'model_file=%s\n' "$model_file_kit"
		printf 'model_why=%s\n' "$model_why"
		printf 'cuda_build=%s\n' "$cuda_build"
		printf 'cuda_build_why=%s\n' "$cuda_build_why"
		printf 'vulkan_build=%s\n' "$vulkan_build"
		printf 'vulkan_build_why=%s\n' "$vulkan_build_why"
		printf 'cudalib=%s\n' "$cudalib"
		printf 'cudalib_why=%s\n' "$cudalib_why"
		printf 'nvrm_library=%s\n' "$nvrm_library"
		printf 'nvrm_library_why=%s\n' "$nvrm_library_why"
		printf 'ptx_compiler=%s\n' "$ptx_compiler"
		printf 'ptx_compiler_why=%s\n' "$ptx_compiler_why"
		printf 'module=%s\n' "$module"
		printf 'module_sha256=%s\n' "$module_sha256"
		printf 'module_why=%s\n' "$module_why"
	} > "$stage/opts" || die "cannot write the kit's opts"
	date -u +%Y.%m.%d > "$stage/VERSION" || die "cannot write the kit's VERSION"

	rmdir "$OUTD" || die "$OUTD is not empty: refusing to replace what is in it"
	if ! mv "$stage" "$OUTD"; then
		mkdir -p "$OUTD" 2> /dev/null || :
		die "cannot move the finished kit into $OUTD"
	fi
	echo "llama-native: $model_name from $models, module $module, cuda_build ${cuda_build:-none}, vulkan_build ${vulkan_build:-none}"
	;;

stage)
	[ $# -eq 2 ] || die "usage: prefetch.sh stage MNT"
	MNT=$2
	case $MNT in
	/*) ;;
	*) die "$MNT is not an absolute path: the hook walks the directories above it" ;;
	esac
	[ -d "$MNT" ] || die "$MNT is not a directory"
	# every path this hook writes is checked before anything is written, so a refusal changes nothing
	no_symlink "$MNT" || die "$MNT is reached through a symbolic link: refusing to change it"
	data=$MNT/usr/local/share/testboot/payload/data
	[ -d "$data" ] || die "$data is not there: this clone was not staged by the kit"
	no_symlink "$data" || die "$data is a symbolic link: refusing to write its notes through it"
	[ -d "$MNT/etc" ] || die "$MNT/etc is not a directory"
	no_symlink "$MNT/etc" || die "$MNT/etc is a symbolic link: refusing to change the rc files through it"
	mkdir -p "$MNT/etc/rc.conf.d" || die "cannot make $MNT/etc/rc.conf.d"
	[ -d "$MNT/etc/rc.conf.d" ] || die "$MNT/etc/rc.conf.d is not a directory"
	no_symlink "$MNT/etc/rc.conf.d" || die "$MNT/etc/rc.conf.d is a symbolic link: refusing to write the drop-ins through it"
	no_symlink "$data/linux-base.txt" || die "$data/linux-base.txt is a symbolic link: refusing to write through it"
	no_symlink "$data/linux-base.log" || die "$data/linux-base.log is a symbolic link: refusing to write through it"
	if [ -e "$MNT/compat/linux" ] || [ -L "$MNT/compat/linux" ]; then
		[ -d "$MNT/compat" ] || die "$MNT/compat is not a directory"
		no_symlink "$MNT/compat" || die "$MNT/compat is a symbolic link: refusing to reach the Linux base through it"
		if [ -e "$MNT/var/db/pkg" ] || [ -L "$MNT/var/db/pkg" ]; then
			[ -d "$MNT/var/db/pkg" ] && [ ! -L "$MNT/var/db/pkg" ] ||
			    die "$MNT/var/db/pkg is not a real directory: refusing to run pkg against it"
		fi
	fi

	# every line that mentions one of the services has to be one the rewrite below can make NO
	files=$(rc_files "$MNT")
	rewrite=
	while IFS= read -r f; do
		[ -n "$f" ] || continue
		[ ! -L "$f" ] || die "$f is a symbolic link: refusing to rewrite it"
		n=0
		while IFS= read -r line || [ -n "$line" ]; do
			n=$((n + 1))
			s=$(printf '%s\n' "$line" | sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*#.*$//' -e 's/[[:space:]]*$//')
			for v in linux_enable box64_enable; do
				case $s in
				*"$v"*)
					case $s in
					"$v"=*) ;;
					*) die "cannot switch $v off: ${f#$MNT}:$n mentions it in a way this payload cannot rewrite: '$s'; set it to NO by hand in the clone" ;;
					esac
					;;
				esac
			done
		done < "$f"
		if grep -Eq '^[[:space:]]*(linux_enable|box64_enable)=' "$f"; then
			rewrite="$rewrite$f
"
		fi
	done <<EOF
$files
EOF
	# a later NO cannot undo an earlier YES, so every assignment is rewritten, and the drop-ins
	# are written last
	while IFS= read -r f; do
		[ -n "$f" ] || continue
		tmp=$(mktemp "$f.llama-native.XXXXXX") || die "cannot make a scratch file beside $f"
		if sed -E 's/^([[:space:]]*(linux_enable|box64_enable))=.*/\1="NO"/' "$f" > "$tmp" &&
		    chmod 644 "$tmp" && mv -f "$tmp" "$f"; then
			:
		else
			rm -f "$tmp"
			die "cannot rewrite $f"
		fi
	done <<EOF
$rewrite
EOF
	write_file "$MNT/etc/rc.conf.d/linux" 'linux_enable="NO"'
	write_file "$MNT/etc/rc.conf.d/box64" 'box64_enable="NO"'
	rc_why "$MNT"
	[ -z "$RC_WHY" ] || die "the clone's rc files still do not switch the services off$RC_WHY"

	# a file system mounted in the Linux base is the host's, not the clone's: nothing is removed through it
	_mnt_below=$(mounted_below "$MNT/compat/linux" "$MNT") || die "the mount table cannot be read: the Linux base of the clone is not touched"
	[ -z "$_mnt_below" ] || die "a file system is mounted in the Linux base of the clone ($_mnt_below): unmount it first, nothing was changed"
	# the Linux base the clone inherited: pkg is asked first, and whatever it leaves behind goes
	if [ ! -e "$MNT/compat/linux" ] && [ ! -L "$MNT/compat/linux" ]; then
		note="there was no Linux base in the clone"
	elif [ -d "$MNT/var/db/pkg" ]; then
		log=$(mktemp "$data/.llama-native.XXXXXXXX") || die "cannot make a scratch file in $data"
		if pkg -r "$MNT" delete -f -y linux_base-rl9 > "$log" 2>&1; then
			if [ -e "$MNT/compat/linux" ] || [ -L "$MNT/compat/linux" ]; then
				rm -rf "$MNT/compat/linux"
				note="pkg deleted linux_base-rl9 and the tree it left behind was removed with rm -rf"
			else
				note="pkg deleted linux_base-rl9"
			fi
		else
			rm -rf "$MNT/compat/linux"
			note="pkg could not delete linux_base-rl9 (see linux-base.log) and the tree was removed with rm -rf"
		fi
		write_file "$data/linux-base.log" "$(cat "$log")"
		rm -f "$log"
	else
		rm -rf "$MNT/compat/linux"
		note="the clone has no package database, so pkg was not asked, and the tree was removed with rm -rf"
	fi
	write_file "$data/linux-base.txt" "$note"
	echo "llama-native: linux_enable and box64_enable are NO in the clone; $note"
	;;

precheck)
	[ $# -eq 2 ] || die "usage: prefetch.sh precheck MNT"
	MNT=$2
	[ -d "$MNT" ] || die "$MNT is not a directory"
	# what is wrong with the clone is refused: the rc files, the Linux base, and the kit the boot
	# will read.  What the kit lacks is not a refusal: the run's own rows say what could not run.
	bad=
	rc_why "$MNT"
	[ -z "$RC_WHY" ] || bad="$bad$RC_WHY"
	if [ -e "$MNT/compat/linux" ] || [ -L "$MNT/compat/linux" ]; then
		bad="$bad; the Linux base is still in the clone at $MNT/compat/linux"
	fi
	data=$MNT/usr/local/share/testboot/payload/data
	[ -f "$data/opts" ] || bad="$bad; $data/opts is missing"
	for f in bench-report.sh run-cuda-native-llama.sh run-vulkan-native-llama.sh lib/native-runner.sh; do
		[ -f "$data/scripts/$f" ] || bad="$bad; $data/scripts/$f is missing"
	done
	keys='models only model_name model_file model_why cuda_build cuda_build_why vulkan_build vulkan_build_why cudalib cudalib_why nvrm_library nvrm_library_why ptx_compiler ptx_compiler_why module module_sha256 module_why'
	if [ -f "$data/opts" ]; then
		# each key once, no line it does not know, and every path a relative one the clone holds
		while IFS= read -r line || [ -n "$line" ]; do
			case $line in
			*=*) k=${line%%=*}; v=${line#*=} ;;
			*) bad="$bad; $data/opts has a line that is not KEY=VALUE: $line"; continue ;;
			esac
			known=
			for want in $keys; do
				[ "$k" != "$want" ] || known=yes
			done
			[ -n "$known" ] || { bad="$bad; $data/opts has a line it does not know: $line"; continue; }
			n=0
			while IFS= read -r l2 || [ -n "$l2" ]; do
				case $l2 in "$k"=*) n=$((n + 1)) ;; esac
			done < "$data/opts"
			[ "$n" -eq 1 ] || bad="$bad; $data/opts records $k more than once ($n times)"
			case $k in
			models | model_file | cuda_build | vulkan_build | cudalib | nvrm_library | ptx_compiler)
				case $v in
				'') ;;
				/*) bad="$bad; $data/opts records $k=$v, which is not inside the kit" ;;
				*/) bad="$bad; $data/opts records $k=$v, which ends in a slash" ;;
				*..*) bad="$bad; $data/opts records $k=$v, which climbs out of the kit" ;;
				*[!A-Za-z0-9._/+-]*) bad="$bad; $data/opts records $k=$v, which holds a character no kit path has" ;;
				*) [ -e "$data/$v" ] || bad="$bad; $data/opts records $k=$v, which the clone does not hold" ;;
				esac
				;;
			module)
				case $v in
				staged | none) ;;
				*) bad="$bad; $data/opts records module=$v, which is neither staged nor none" ;;
				esac
				;;
			esac
		done < "$data/opts"
		for want in $keys; do
			grep -q "^$want=" "$data/opts" || bad="$bad; $data/opts does not record $want"
		done
		mod=$(sed -n 's/^module=//p' "$data/opts" | tail -1)
		want_sha=$(sed -n 's/^module_sha256=//p' "$data/opts" | tail -1)
		if [ "$mod" = staged ]; then
			if [ ! -f "$data/module/nvidia.ko" ]; then
				bad="$bad; $data/module/nvidia.ko is missing"
			elif [ -z "$want_sha" ] || [ "$(sha256 -q "$data/module/nvidia.ko")" != "$want_sha" ]; then
				bad="$bad; $data/module/nvidia.ko is not the file whose sha256 the kit recorded ($want_sha)"
			fi
		fi
	fi
	if [ -n "$bad" ]; then
		die "the clone is not ready$bad"
	fi

	# what the run will find missing, and what its runners will refuse: asked of the staged helper
	kopt() { sed -n "s/^$1=//p" "$data/opts" 2> /dev/null | tail -1; }
	will=
	[ -n "$(kopt model_file)" ] || will="$will, no model"
	[ "$(kopt module)" = staged ] || will="$will, no module"
	for k in cuda_build vulkan_build cudalib nvrm_library ptx_compiler; do
		[ -n "$(kopt "$k")" ] || will="$will, no $k"
	done
	for k in cuda_build vulkan_build; do
		v=$(kopt "$k")
		[ -z "$v" ] && continue
		[ -d "$data/$v" ] || continue
		b=${k%_build}
		why=
		if why=$(cd "$data/$v" && . "$data/scripts/lib/native-runner.sh" && nr_backend_library . "$b" 2>&1); then :; fi
		if [ -n "$why" ]; then
			will="$will, $b build: $why"
			continue
		fi
		if [ -f "$data/$v/llama-bench" ]; then
			why=
			if why=$(. "$data/scripts/lib/native-runner.sh" && nr_native_program "$data/$v/llama-bench" 2>&1); then :; fi
			[ -z "$why" ] || will="$will, $b build: $why"
		fi
	done
	v=$(kopt cudalib)
	if [ -n "$v" ] && [ -d "$data/$v" ]; then
		for l in libcuda.so.1 libcudart-native.so.13; do
			[ -e "$data/$v/$l" ] || will="$will, no $l in $v"
		done
	fi
	if [ -n "$will" ]; then
		echo "llama-native: the clone is ready; the run will find${will}"
	else
		echo "llama-native: the clone is ready; the model, both builds, the module and our libraries are in the kit"
	fi
	;;

*)
	die "usage: prefetch.sh check | stage MNT | precheck MNT | prefetch OUTDIR"
	;;
esac
