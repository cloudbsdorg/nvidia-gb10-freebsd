# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native-runner.sh - what a native llama.cpp runner requires before it runs a
# program (Track #2433).  run-cuda-native-llama.sh and run-vulkan-native-llama.sh
# source this file first; it is not a program of its own, and a runner that
# cannot find it refuses to run anything.
#
# Nothing here runs a binary to learn what it is, and nothing here starts a
# program it has not read first.
#
# It is sourced: it sets no shell option and exports nothing, and it has no
# shebang of its own.  The directive below tells a shell linter which shell
# it is written for.
# shellcheck shell=sh

# The interpreter of every dynamically linked FreeBSD program
NR_FREEBSD_INTERP=/libexec/ld-elf.so.1

# The two tools that check a tool path.  They are called by absolute path: the path being checked
# cannot be trusted to supply them.
NR_STAT=/usr/bin/stat
NR_ID=/usr/bin/id

die() { printf '%s\n' "$1" >&2; exit 1; }
usage() { printf 'usage: %s PROG [ARG...]\n' "$0" >&2; exit 2; }

# nr_trusted_tool_path VALUE LABEL: every directory of the colon-separated tool path VALUE is one that
# only root or the caller can write.  LABEL says where the path came from.  An empty part would mean
# the current directory, so it is refused with the rest.
nr_trusted_tool_path() {
	[ -x "$NR_STAT" ] && [ -x "$NR_ID" ] ||
	    die "cannot check the tool path: $NR_STAT or $NR_ID is not there; refusing to run anything"
	_tp_me=$("$NR_ID" -u) ||
	    die "cannot check the tool path: $NR_ID did not answer; refusing to run anything"
	_tp_rest=$1
	while :; do
		case $_tp_rest in
		*:*) _tp_d=${_tp_rest%%:*}; _tp_rest=${_tp_rest#*:} ;;
		*) _tp_d=$_tp_rest; _tp_rest= ;;
		esac
		[ -n "$_tp_d" ] ||
		    die "$2 has an empty part, which would search the current directory: refusing to run anything"
		[ -d "$_tp_d" ] || die "$2 names $_tp_d, which is not a directory: refusing to run anything"
		_tp_st=$("$NR_STAT" -f '%u %Lp' "$_tp_d" 2> /dev/null) ||
		    die "cannot read the owner and mode of $_tp_d: refusing to run anything"
		_tp_uid=${_tp_st%% *}
		_tp_mode=${_tp_st#* }
		if [ "$_tp_uid" != 0 ] && [ "$_tp_uid" != "$_tp_me" ]; then
			die "$2 names $_tp_d, which is owned by uid $_tp_uid and not by root or by you: refusing to run anything"
		fi
		case $_tp_mode in
		*[2367][0-7]) die "$2 names $_tp_d, which its group can write (mode $_tp_mode): refusing to run anything" ;;
		esac
		case $_tp_mode in
		*[2367]) die "$2 names $_tp_d, which anyone can write (mode $_tp_mode): refusing to run anything" ;;
		esac
		[ -n "$_tp_rest" ] || break
	done
}

# nr_elf_key CLASS MACHINE: readelf's class and machine words as one key, so that the wording of one
# readelf (GNU or LLVM) compares with another's
nr_elf_key() { printf '%s' "$1 $2" | tr '[:upper:]' '[:lower:]' | tr -d ' -'; }

# nr_elf_key_of_this_machine: the key readelf's header has for a program of this machine.  A machine
# this runner has no entry for is not guessed at.
nr_elf_key_of_this_machine() {
	case $(uname -m) in
	amd64) nr_elf_key ELF64 'Advanced Micro Devices X86-64' ;;
	arm64) nr_elf_key ELF64 AArch64 ;;
	*) return 1 ;;
	esac
}

# nr_native_program PROG: PROG is an ELF program of this machine, linked for FreeBSD.  A program with
# an interpreter has to name the FreeBSD one; a program without is a static binary and has to carry
# the FreeBSD brand.
nr_native_program() {
	_np=$1
	command -v readelf > /dev/null 2>&1 ||
	    die "cannot read the program headers of $_np: readelf is not on the tool path; refusing to run it"
	_np_hdr=$(readelf -h "$_np" 2> /dev/null) ||
	    die "refusing $_np: it is not an ELF file this machine can run"
	_np_class=$(printf '%s\n' "$_np_hdr" | sed -n 's/^[[:space:]]*Class:[[:space:]]*//p')
	_np_machine=$(printf '%s\n' "$_np_hdr" | sed -n 's/^[[:space:]]*Machine:[[:space:]]*//p')
	_np_want=$(nr_elf_key_of_this_machine) ||
	    die "refusing $_np: this runner does not know the ELF machine of a $(uname -m) machine"
	if [ "$(nr_elf_key "$_np_class" "$_np_machine")" != "$_np_want" ]; then
		die "refusing $_np: it is built for $_np_machine and this machine is $(uname -m)"
	fi
	_np_interp=$(readelf -l "$_np" 2> /dev/null | sed -n 's/.*\[Requesting program interpreter: \(.*\)\]$/\1/p')
	case $_np_interp in
	"$NR_FREEBSD_INTERP") ;;
	'')
		_np_brand=$(brandelf -v "$_np" 2> /dev/null) ||
		    die "cannot read the ELF brand of $_np; refusing to run it"
		case $_np_brand in
		*"brand 'FreeBSD'"*) ;;
		*) die "refusing $_np: it is a static binary whose brand is not FreeBSD" ;;
		esac
		;;
	*) die "refusing $_np: it is not a native FreeBSD binary (its interpreter is $_np_interp)" ;;
	esac
}

# nr_is_shared_object FILE: FILE is an ELF shared object.  The type is DYN, there is no interpreter
# and there is no entry point, which is what tells a library from a position-independent program:
# readelf's own word for the type differs between GNU and LLVM, so it is not used.
nr_is_shared_object() {
	readelf -h "$1" > /dev/null 2>&1 || return 1
	readelf -h "$1" 2> /dev/null | grep -q '^[[:space:]]*Type:[[:space:]]*DYN' || return 1
	readelf -l "$1" 2> /dev/null | grep -q 'INTERP' && return 1
	_so_e=$(readelf -h "$1" 2> /dev/null | sed -n 's/^[[:space:]]*Entry point address:[[:space:]]*//p')
	_so_e=${_so_e#0x}
	while :; do
		case $_so_e in
		0?*) _so_e=${_so_e#0} ;;
		*) break ;;
		esac
	done
	[ -z "$_so_e" ] || [ "$_so_e" = 0 ]
}

# nr_backend_library DIR NAME: the build in DIR carries its NAME backend as a real ELF shared object,
# named libggml-NAME.so or libggml-NAME.so.VERSION the way the backend's libraries are.
nr_backend_library() {
	_bl_found=
	_bl_why=
	for _bl_f in "$1/libggml-$2.so" "$1"/libggml-"$2".so.*; do
		if [ ! -e "$_bl_f" ] && [ ! -L "$_bl_f" ]; then continue; fi
		_bl_found=yes
		if [ -L "$_bl_f" ] && [ ! -e "$_bl_f" ]; then
			_bl_why="$_bl_f is a symbolic link that names nothing"
		elif [ ! -f "$_bl_f" ]; then
			_bl_why="$_bl_f is not a file"
		elif nr_is_shared_object "$_bl_f"; then
			return 0
		else
			_bl_why="$_bl_f is not an ELF shared object (it is empty, or a program, or another kind of file)"
		fi
	done
	if [ -z "$_bl_found" ]; then
		die "the build in $1 has no $2 backend (there is no libggml-$2.so beside its programs)"
	fi
	die "the build in $1 cannot use its $2 backend: $_bl_why"
}

# nr_no_foreign DIR LABEL LIBNAME...: DIR holds none of the libraries named, so that the run cannot
# load one that is not ours.  LABEL says what DIR is.
nr_no_foreign() {
	_nf_dir=$1
	_nf_label=$2
	shift 2
	for _nf_lib in "$@"; do
		if [ -e "$_nf_dir/$_nf_lib" ] || [ -L "$_nf_dir/$_nf_lib" ]; then
			die "$_nf_label $_nf_dir holds its own $_nf_lib, which the run would load instead of ours"
		fi
	done
}

# nr_same_dir A B: A and B name the same directory
nr_same_dir() {
	[ -d "$1" ] && [ -d "$2" ] || return 1
	[ "$(CDPATH= cd -- "$1" 2> /dev/null && pwd -P)" = "$(CDPATH= cd -- "$2" 2> /dev/null && pwd -P)" ]
}

# nr_inherited_path_clean SKIPDIR LIBNAME...: no directory the caller left on LD_LIBRARY_PATH holds
# one of the libraries named.  SKIPDIR, when it is not empty, is the directory the run itself puts
# first, which is not the caller's to answer for.
nr_inherited_path_clean() {
	_ip_skip=$1
	shift
	[ -n "${LD_LIBRARY_PATH:-}" ] || return 0
	_ip_rest=$LD_LIBRARY_PATH
	while :; do
		case $_ip_rest in
		*:*) _ip_d=${_ip_rest%%:*}; _ip_rest=${_ip_rest#*:} ;;
		*) _ip_d=$_ip_rest; _ip_rest= ;;
		esac
		[ -n "$_ip_d" ] ||
		    die "LD_LIBRARY_PATH has an empty part, which would search the current directory: refusing to run anything"
		if [ -z "$_ip_skip" ] || ! nr_same_dir "$_ip_d" "$_ip_skip"; then
			nr_no_foreign "$_ip_d" "a directory on the caller's LD_LIBRARY_PATH," "$@"
		fi
		[ -n "$_ip_rest" ] || break
	done
}
