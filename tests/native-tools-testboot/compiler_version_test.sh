#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# compiler_version_test.sh - the kit asks the compiler binary what it is (nvptx-compile --version), and the files beside it do not decide.
# The compiler of the pin (compiler-pin.tsv) answers "commit: <the pin>", "modified: no", "source: git"; the checks of the build
# (device/build-guard.sh, device/compiler-record.sh), of the stage and the clone (guard_device_build) and of the kit row (device_build_ok)
# all go through guard_compiler_answer and guard_compiler_record, which refuse the others.  The binaries are real ones, never a script that
# says what it likes:
#   NVPTX_PINNED    nvptx-compile built from a git tree of the pinned commit with no changes
#   NVPTX_MODIFIED  the same commit, built from a tree with a changed file       (modified: yes)
#   NVPTX_ARCHIVE   the same commit, built from an unpacked archive with -Dnvptx-commit  (source: option, modified: unknown)
#   NVPTX_OLD       a compiler older than the answer: it has no --version (it prints its usage)
# A binary that is not given is a skipped case, and the script ends 3 when it skipped any; nothing is a pass without a compiler.
# usage: NVPTX_PINNED=... NVPTX_MODIFIED=... NVPTX_ARCHIVE=... NVPTX_OLD=... sh compiler_version_test.sh   (TMPDIR names a scratch directory)
set -u

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
: "${TMPDIR:?set TMPDIR to the scratch directory}"
work=$(mktemp -d "$TMPDIR/compiler-version.XXXXXXXX") || exit 2
trap 'rm -rf "$work"' EXIT
passed=0
failed=0
skipped=0
ok() { passed=$((passed + 1)); printf 'ok   %s\n' "$1"; }
bad() { failed=$((failed + 1)); printf 'FAIL %s\n' "$1"; }
skip() { skipped=$((skipped + 1)); printf 'skip %s\n' "$1"; }
. "$here/guard.sh"
recorder=$here/device/compiler-record.sh

have() { eval "_b=\${$1:-}"; [ -n "$_b" ] && [ -x "$_b" ] || { skip "$1 is not set to a compiler: its cases did not run"; return 1; }; }
hash_of() { sha256 -q "$1" 2> /dev/null || sha256sum "$1" | cut -d' ' -f1; }
# a staged directory with this binary, the record of its build for COMMIT (written by hand, with the true hash of the binary: the record
# is right, so that what is judged is the binary), and a pin
stage() { # stage NAME BINARY RECORDED_COMMIT PIN_COMMIT
	mkdir -p "$work/$1"
	cp "$2" "$work/$1/nvptx-compile"
	printf 'openmesa\t%s\n%s\tnvptx-compile\n' "$3" "$(hash_of "$work/$1/nvptx-compile")" > "$work/$1/compiler-build.tsv"
	printf 'openmesa\t%s\n' "$4" > "$work/$1.pin"
}
refused() { # refused WHAT NAME PATTERN: guard_compiler_record refuses the stage, for the reason PATTERN names
	_l=$(guard_compiler_record "$work/$2" "$work/$2.pin") && { bad "$1: accepted"; return; }
	case $_l in *"$3"*) ok "$1" ;; *) bad "$1: refused for another reason: $_l" ;; esac
}

if have NVPTX_PINNED; then
	pinned=$("$NVPTX_PINNED" --version < /dev/null | awk '$1 == "commit:" { print $2 }')
	other=2222222222222222222222222222222222222222
	stage good "$NVPTX_PINNED" "$pinned" "$pinned"
	_l=$(guard_compiler_record "$work/good" "$work/good.pin") && ok "the compiler of the pin, with its record, is accepted" || bad "the compiler of the pin is refused: $_l"
	# the record and the pin agree on a commit that is not the compiler's: the files are consistent, the binary is not what they say
	stage wrong-agreement "$NVPTX_PINNED" "$other" "$other"
	refused "a record and a pin that agree on a wrong commit do not make the binary that commit" wrong-agreement "nvptx-compile says it was built from $pinned"
	# the record names the pin and the binary says another one: a binary that is not the pinned one
	stage wrong-record "$NVPTX_PINNED" "$other" "$pinned"
	refused "a record that does not name the commit of the pin is refused" wrong-record "the pin is $pinned"
	# the record of the compiler-record script: right commit, binary that answers
	rm -f "$work/rec.tsv"
	if sh "$recorder" "$NVPTX_PINNED" "$pinned" "$work/rec.tsv" > /dev/null 2>&1 && [ "$(sed -n 1p "$work/rec.tsv")" = "openmesa	$pinned" ]; then
		ok "compiler-record.sh writes the record of the compiler of the pin"
	else
		bad "compiler-record.sh does not write the record of the compiler of the pin"
	fi
	rm -f "$work/rec.tsv"
	sh "$recorder" "$NVPTX_PINNED" "$other" "$work/rec.tsv" > "$work/msg" 2>&1
	if [ $? -eq 1 ] && [ ! -e "$work/rec.tsv" ] && grep -q "says it was built from $pinned" "$work/msg"; then
		ok "compiler-record.sh refuses a commit that the binary does not say, and leaves no record"
	else
		bad "compiler-record.sh with a commit the binary does not say: $(cat "$work/msg")"
	fi
	# a hash that cannot be made: the binary runs but cannot be read (mode 111): no record, an error
	cp "$NVPTX_PINNED" "$work/unreadable"
	chmod 111 "$work/unreadable"
	rm -f "$work/rec.tsv"
	sh "$recorder" "$work/unreadable" "$pinned" "$work/rec.tsv" > "$work/msg" 2>&1
	if [ $? -eq 1 ] && [ ! -e "$work/rec.tsv" ] && grep -q 'cannot be made' "$work/msg"; then
		ok "compiler-record.sh ends with an error and no record when the hash cannot be made"
	else
		bad "compiler-record.sh with an unreadable binary: status $?, $(cat "$work/msg")"
	fi
	# the file mode: the script is executable, and every call of it in the kit goes through sh anyway
	[ -x "$recorder" ] && ok "compiler-record.sh is executable" || bad "compiler-record.sh is not executable (mode $(stat -f %Lp "$recorder" 2> /dev/null || stat -c %a "$recorder"))"
	# the answer of the binary: the three words
	_l=$(guard_compiler_answer "$NVPTX_PINNED") && [ "$_l" = "pass $pinned clean git" ] && ok "guard_compiler_answer reads the answer of the compiler of the pin" || bad "guard_compiler_answer: $_l"
	if have NVPTX_MODIFIED; then
		stage modified "$NVPTX_MODIFIED" "$pinned" "$pinned"
		refused "a compiler built from a tree with changes is refused, whatever its record says" modified "modified"
	fi
	if have NVPTX_ARCHIVE; then
		stage archive "$NVPTX_ARCHIVE" "$pinned" "$pinned"
		refused "a compiler built from an archive (the commit came from a build option, the changes are unknown) is refused" archive "option"
	fi
	if have NVPTX_OLD; then
		stage old "$NVPTX_OLD" "$pinned" "$pinned"
		refused "a compiler that has no --version is refused, whatever its record says" old "answer"
		rm -f "$work/rec.tsv"
		if sh "$recorder" "$NVPTX_OLD" "$pinned" "$work/rec.tsv" > /dev/null 2>&1 || [ -e "$work/rec.tsv" ]; then
			bad "compiler-record.sh writes a record for a compiler that has no --version"
		else
			ok "compiler-record.sh refuses a compiler that has no --version"
		fi
	fi
fi

echo "compiler_version_test: $passed passed, $failed failed, $skipped skipped"
[ "$failed" -eq 0 ] || exit 1
[ "$skipped" -eq 0 ] || exit 3
