#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# uvm_dependency_doc_test.sh - the documents say what the uvm-bsd modules
# depend on, and only that (Track #2433, audit step 1).
#
# The facts, from the uvm-bsd repository: nvidia-uvm.ko declares only
# MODULE_DEPEND(nvidia_uvm, nvidia, ...) (sys/uvm_main.c) and needs no Linux
# layer; the optional bridge nvidia-uvm-linux.ko declares nvidia_uvm plus
# linux_common plus linux64elf (arm64) or linux64 (amd64); `make build-native`
# builds the native module alone, `make build` builds both, and
# `make install WITH_LINUX=1` installs the bridge (opt-in).
#
# Cases, for README.md and docs/LINUX-DEPENDENCY-AUDIT.md:
#   (a) no sentence names the native nvidia-uvm.ko together with a Linux layer
#       (Linuxulator, linux64, linux_common, linux_ioctl) unless it also says
#       the native module needs none; sentences are read across line wraps;
#       the wordings of the old claims are refused as well
#   (b) a line names the bridge nvidia-uvm-linux.ko as optional; the README
#       gives both loader.conf variable and WITH_LINUX=1, and ties Linux
#       binaries to the bridge
#   (c) planted wrong wording (exact, paraphrased, wrapped, hidden behind an
#       excluded word) is caught; planted correct wording passes
# UVM_DEP_DOC_REPO=DIR runs the same checks on another checkout of the documents.
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
REPO=${UVM_DEP_DOC_REPO:-$(CDPATH= cd -- "$HERE/.." && pwd -P)}
FAILED=0
LC_ALL=C
export LC_ALL
ok() { printf 'ok   %s\n' "$*"; }
fail() { printf 'FAIL %s\n' "$*"; FAILED=1; }

base=${TMPDIR:-}
case $base in
''|/tmp|/tmp/*) base=$HERE/../work/tmp ;;
esac
mkdir -p -- "$base" || exit 1
T=$(mktemp -d "$base/uvm-dep-doc.XXXXXX") || exit 1
trap 'rm -rf -- "${T:?}"' EXIT
trap 'exit 130' HUP INT TERM

BRIDGE_MODULE='nvidia-uvm-linux.ko'
BRIDGE_LOADER_VAR='nvidia_uvm_linux_load'
BRIDGE_INSTALL_FLAG='WITH_LINUX=1'
NATIVE_MODULE='nvidia-uvm.ko'
# a commit hash in running text: seven to forty hex digits with at least one digit and one letter, standing alone
HEX_TOKEN='(^|[^0-9A-Za-z_./-])[0-9a-f]{7,40}($|[^0-9A-Za-z_./-])'
NATIVE_NAME='nvidia[-_]uvm([^-_[:alnum:]]|$)'
# a sentence about the native module and a Linux layer must contain one of these
NEEDS_NONE='needs no Linux|no Linux layer|declares only|does not depend|does not need'
POSITIVE_DEPEND='(depend|need|require|rely|relie)(s|d|ed|ing)?([^a-z]|$)'
LINUX_LAYER='Linuxulator|linux64|linux_common|linux_ioctl|Linux layer|Linux compat'
EXPECTED='expected: the native nvidia-uvm.ko declares only its nvidia dependency and needs no Linux layer; only the optional bridge nvidia-uvm-linux.ko needs the Linuxulator'

# the wordings of the old claims, one per line: the single list both the check and its planted cases read
old_patterns() {
	cat <<'EOF'
Unconditional Linux `MODULE_DEPEND`
`nvidia-uvm.ko` depends on the Linuxulator
`nvidia-uvm.ko` module from uvm-bsd currently depends on the Linuxulator
CUDA additionally needs `nvidia-uvm.ko` and Linuxulator changes
uvm_main.c:450-456
EOF
}
old_patterns > "$T/old.txt"

# sentences <file>: one sentence per line, line wraps joined; table rows and list items stay whole
sentences() {
	awk '
	function flush() { if (buf != "") { n = split(buf, s, /(\. |; |: | [|] )/); for (i = 1; i <= n; i++) print s[i]; buf = "" } }
	/<!-- uvm-deps:begin -->/ { flush(); skip = 1; next }
	/<!-- uvm-deps:end -->/ { skip = 0; next }
	skip { next }
	/^[[:space:]]*$/ { flush(); next }
	/^\|/ { flush(); buf = $0; flush(); next }
	/^[[:space:]]*[-*] / || /^[[:space:]]*[0-9]+\. / { flush(); buf = $0; next }
	{ buf = (buf == "" ? $0 : buf " " $0) }
	END { flush() }' "$1"
}

# old_wording <file>: each wrong claim, one line each, prefixed with the rule that fired
old_wording() {
	grep -n -F -f "$T/old.txt" "$1" | sed 's/^/[old wording] /'
	sentences "$1" | grep -E -e "$NATIVE_NAME" | grep -E -i -e "$LINUX_LAYER" > "$T/cand.txt"
	# a clause without a statement that the module needs no Linux layer
	grep -v -E -i -e "$NEEDS_NONE" "$T/cand.txt" | sed 's/^/[native module and a Linux layer] /'
	# a clause with such a statement that still says, outside it, that the module depends on one
	grep -E -i -e "$NEEDS_NONE" "$T/cand.txt" | awk -v neg="$(printf '%s' "$NEEDS_NONE" | tr 'A-Z' 'a-z')" -v verb="$POSITIVE_DEPEND" -v layer="$(printf '%s' "$LINUX_LAYER" | tr 'A-Z' 'a-z')" '
	{ l = tolower($0); gsub(neg, "", l); if (l ~ verb ".*(" layer ")" || l ~ "(" layer ").*" verb) print "[positive dependency beside a negation] " $0 }'
}

# names_bridge <file>: success when a line of <file> names the bridge module and calls it optional
names_bridge() {
	sentences "$1" | grep -F -e "$BRIDGE_MODULE" | grep -i -e "optional" | grep -v -i -E "not optional|non-optional" | grep -q .
}

README=$REPO/README.md
AUDIT=$REPO/docs/LINUX-DEPENDENCY-AUDIT.md

for f in "$README" "$AUDIT"; do
	n=${f#"$REPO"/}
	if [ ! -r "$f" ]; then
		fail "$n is missing or unreadable"
		continue
	fi
	# the markers hide a table from the prose checks: the README has none, and the audit's block holds only table rows
	if [ "$f" = "$README" ] && grep -q 'uvm-deps:' "$f"; then
		fail "$n: has uvm-deps markers, which only the audit may carry"
		continue
	fi
	if [ "$f" = "$AUDIT" ] && awk '/uvm-deps:begin/ { on = 1; next } /uvm-deps:end/ { on = 0 } on && $0 != "" && $0 !~ /^\|/ { bad = 1 } END { exit !bad }' "$f"; then
		fail "$n: the uvm-deps block holds something other than table rows; move the prose outside the markers"
		continue
	fi
	if [ "$(grep -c '<!-- uvm-deps:begin -->' "$f")" != "$(grep -c '<!-- uvm-deps:end -->' "$f")" ]; then
		fail "$n: unbalanced uvm-deps markers (the text between them is not checked as prose)"
		continue
	fi
	hits=$(old_wording "$f")
	if [ -z "$hits" ]; then
		ok "$n: no claim that the native $NATIVE_MODULE needs the Linuxulator"
	else
		fail "$n: wrong dependency claim:"
		printf '%s\n' "$hits" | sed 's/^/       /'
		printf '       %s\n' "$EXPECTED"
	fi
	if names_bridge "$f"; then
		ok "$n: a line names $BRIDGE_MODULE as optional"
	else
		fail "$n: no line names $BRIDGE_MODULE as optional (add one; $EXPECTED)"
	fi
done

if [ -r "$README" ]; then
	if grep -q -F -e "$BRIDGE_LOADER_VAR" "$README" && grep -q -F -e "$BRIDGE_INSTALL_FLAG" "$README"; then
		ok "README.md: says how the optional bridge is loaded and installed"
	else
		fail "README.md: does not say both how the bridge is loaded ($BRIDGE_LOADER_VAR) and installed ($BRIDGE_INSTALL_FLAG)"
	fi
	if sentences "$README" | grep -E 'Linux (CUDA )?binar' | grep -F -e "$BRIDGE_MODULE" | grep -q .; then
		ok "README.md: Linux binaries are tied to $BRIDGE_MODULE"
	else
		fail "README.md: no line ties Linux binaries to $BRIDGE_MODULE"
	fi
fi

# (c) planted wording
plant() {	# plant <name> <text> <expect: caught|clean>
	printf '%s\n' "$2" > "$T/plant.md"
	_hits=$(old_wording "$T/plant.md")
	if [ "$3" = caught ] && [ -n "$_hits" ]; then
		ok "planted wrong wording is caught: $1"
	elif [ "$3" = clean ] && [ -z "$_hits" ]; then
		ok "planted correct wording passes: $1"
	else
		fail "planted wording misjudged ($3 expected): $1"
	fi
}
while IFS= read -r old; do
	plant "old claim: $old" "text $old more text" caught
done < "$T/old.txt"
plant paraphrase 'nvidia-uvm.ko currently relies on the Linuxulator layer.' caught
plant wrapped 'the native `nvidia-uvm.ko`
depends on the Linuxulator.' caught
plant 'two native names, one clause' 'Both nvidia-uvm.ko and the bridge depend on the Linuxulator.' caught
plant 'does-not word hides it' 'nvidia-uvm.ko depends on the Linuxulator and does not work without it.' caught
plant 'no-Linux words hide it' 'nvidia-uvm.ko depends on linux64; there is no Linux alternative.' caught
plant 'clause hides it' 'nvidia-uvm.ko depends on the Linuxulator; the bridge declares only a shim.' caught
plant 'negation in another clause' 'nvidia-uvm.ko does not depend on nvidia_linux but depends on the Linuxulator.' caught
plant 'underscore name' 'nvidia_uvm depends on linux64.' caught
plant 'declares only, then depends' 'nvidia-uvm.ko declares only nvidia, but depends on the Linuxulator.' caught
plant 'required after the layer' 'nvidia-uvm.ko declares only nvidia, but the Linuxulator is required by it.' caught
plant 'wrapped list item' '- The native `nvidia-uvm.ko`
  depends on the Linuxulator.' caught
plant 'layer wording' 'nvidia-uvm.ko depends on the Linux layer.' caught
plant 'layer wording, negated' 'nvidia-uvm.ko needs no Linux layer.' clean
plant 'base verb' 'nvidia-uvm.ko declares only nvidia, but must depend on the Linuxulator.' caught
plant 'plural need' 'nvidia-uvm.ko declares only nvidia, but programs still need the Linuxulator.' caught
plant 'no .ko spelling' 'nvidia-uvm depends on the Linuxulator.' caught
plant 'device node only' 'Open /dev/nvidia-uvm as a user.' clean
plant 'bridge named first, colon' 'The bridge needs the Linuxulator: nvidia-uvm.ko declares only nvidia.' clean
plant 'table row, cells apart' '| bridge | depends on the Linuxulator | nvidia-uvm.ko does not depend on it |' clean
plant correct 'nvidia-uvm.ko needs no Linux layer; the optional bridge nvidia-uvm-linux.ko does.' clean
plant 'correct, wrapped' 'The native `nvidia-uvm.ko` declares only
its nvidia dependency, unlike the Linuxulator bridge.' clean

printf 'nvidia-uvm-linux.ko is required for CUDA.\nSomething else is optional.\n' > "$T/split.md"
if names_bridge "$T/split.md"; then
	fail "the bridge and the word optional on different lines pass names_bridge"
else
	ok "the bridge and the word optional on different lines are refused"
fi
printf 'nvidia-uvm-linux.ko is not optional.\n' > "$T/not.md"
if names_bridge "$T/not.md"; then fail "a denied optional passes names_bridge"; else ok "a denied optional is refused"; fi
printf 'The optional bridge nvidia-uvm-linux.ko loads for Linux binaries.\n' > "$T/good.md"
names_bridge "$T/good.md" && ok "optional bridge on one line passes" || fail "optional bridge on one line is refused"
printf 'nothing about the bridge here\n' > "$T/none.md"
if names_bridge "$T/none.md"; then
	fail "a document without the bridge passes names_bridge"
else
	ok "a document without the bridge is refused"
fi
# check_hashes <readme> <audit>: print one line per problem with the commits the documents name.  The README links
# every uvm-bsd commit it names to its own commit page; the audit may name only commits the README links.
check_hashes() {
	_hashes=$(grep -o "uvm-bsd/commit/[0-9a-f]*" "$1" | sed "s#.*/##" | sort -u)
	if [ -z "$_hashes" ]; then
		echo "README names no uvm-bsd commit link"
		return
	fi
	_rest=$(cat "$1")
	for _h in $_hashes; do
		_rest=$(printf '%s\n' "$_rest" | sed "s#\[$_h\](https://github\.com/cloudbsdorg/uvm-bsd/commit/$_h)##g")
	done
	# a hash left over, linked or not, is bare or linked to another commit
	printf '%s\n' "$_rest" | grep -o -E "$HEX_TOKEN" | tr -d ' ,.()[]`:;' | grep '[0-9]' | grep '[a-f]' |
	    sed 's/^/README names a commit without its own link: /'
	printf '%s\n' "$_rest" | grep -E -o "$(printf '%s' "$_hashes" | tr '\n' '|' | sed 's/|$//')" |
	    sed 's/^/README names a linked commit again without a link: /'
	grep -o -E 'uvm-bsd [0-9a-f]{7,40}' "$2" | cut -d' ' -f2 | sort -u | while read -r _a; do
		printf '%s\n' "$_hashes" | awk -v a="$_a" 'index($0, a) == 1 || index(a, $0) == 1 { f = 1 } END { exit !f }' || echo "audit names commit $_a, which the README does not link"
	done
}
# the structured table of declared dependencies: module, then the set of modules it depends on
DEPS_EXPECTED='nvidia-uvm.ko nvidia
nvidia-uvm-linux.ko linux64 linux64elf linux_common nvidia_uvm'
# doc_deps <audit>: the table between the markers as "module dep dep ..." lines, dependencies sorted
doc_deps() {
	awk '/<!-- uvm-deps:end -->/ { on = 0 } on && /^\| `/ { print } /<!-- uvm-deps:begin -->/ { on = 1 }' "$1" |
	while IFS= read -r _row; do
		_mod=$(printf '%s\n' "$_row" | awk -F'|' '{ print $2 }' | grep -o '`[^`]*`' | tr -d '`')
		_dep=$(printf '%s\n' "$_row" | awk -F'|' '{ print $3 }' | grep -o '`[^`]*`' | tr -d '`' | sort | tr '\n' ' ')
		printf '%s %s\n' "$_mod" "${_dep% }"
	done
}
# check_deps <audit>: one line per difference between the table and the expected set
check_deps() {
	_begin=$(grep -c '<!-- uvm-deps:begin -->' "$1")
	_end=$(grep -c '<!-- uvm-deps:end -->' "$1")
	if [ "$_begin" != 1 ] || [ "$_end" != 1 ]; then
		echo "expected one uvm-deps:begin and one uvm-deps:end marker, found $_begin and $_end"
		return
	fi
	# the architecture of each Linux module of the bridge is part of the statement
	awk '/uvm-deps:begin/ { on = 1 } on { print } /uvm-deps:end/ { on = 0 }' "$1" | grep -F -e '`linux64elf` (arm64)' | grep -q -F -e '`linux64` (amd64)' ||
	    echo "the table does not say linux64elf is arm64 and linux64 is amd64"
	doc_deps "$1" > "$T/deps.doc"
	printf '%s\n' "$DEPS_EXPECTED" > "$T/deps.exp"
	if [ ! -s "$T/deps.doc" ]; then
		echo "no dependency table between the uvm-deps markers"
		return
	fi
	sort "$T/deps.exp" -o "$T/deps.exp"; sort "$T/deps.doc" -o "$T/deps.doc"
	diff "$T/deps.exp" "$T/deps.doc" | grep -E '^[<>]' | sed 's/^</expected:/; s/^>/documented:/'
}
# src_deps <uvm-bsd checkout>: the MODULE_DEPEND declarations of the sources in the same shape as the table
src_deps() {
	_root=$1
	for _pair in "nvidia-uvm.ko nvidia_uvm sys/uvm_main.c" "nvidia-uvm-linux.ko nvidia_uvm_linux sys/linux/uvm_linux.c"; do
		set -- $_pair
		_d=$(sed -n "s/^MODULE_DEPEND($2, \\([A-Za-z0-9_]*\\),.*/\\1/p" "$_root/$3" 2>/dev/null | sort -u | tr '\n' ' ')
		printf '%s %s\n' "$1" "${_d% }"
	done
}

if [ -r "$README" ] && [ -r "$AUDIT" ]; then
	_problems=$(check_hashes "$README" "$AUDIT")
	if [ -z "$_problems" ]; then
		ok "uvm-bsd commits: every one the README names is its own link, and the audit names only linked ones"
	else
		fail "uvm-bsd commits:"
		printf '%s\n' "$_problems" | sed 's/^/       /'
	fi
	if grep -q -E 'verified at uvm-bsd [0-9a-f]{7,40}' "$AUDIT"; then
		ok "the audit names the commit it verified the dependencies at"
	else
		fail "the audit does not say 'verified at uvm-bsd <commit>'"
	fi
	_problems=$(check_deps "$AUDIT")
	if [ -z "$_problems" ]; then
		ok "the audit's dependency table matches the expected declared dependencies"
	else
		fail "the audit's dependency table differs from the expected one:"
		printf '%s\n' "$_problems" | sed 's/^/       /'
	fi
	# the declarations in the sources, when a uvm-bsd checkout is at hand
	_src=${UVM_BSD_SRC:-${GB10_WORK:-$HOME/work/gb10}/nvidia-uvm-freebsd}
	if [ -r "$_src/sys/uvm_main.c" ] && [ -r "$_src/sys/linux/uvm_linux.c" ]; then
		src_deps "$_src" | sort > "$T/deps.src"
		doc_deps "$AUDIT" | sort > "$T/deps.doc"
		if diff "$T/deps.src" "$T/deps.doc" > "$T/deps.diff"; then
			ok "the table matches the MODULE_DEPEND lines of $_src"
		else
			fail "the table differs from the MODULE_DEPEND lines of $_src:"
			sed 's/^/       /' "$T/deps.diff"
		fi
	else
		if [ -n "${UVM_BSD_SRC:-}" ]; then
			fail "UVM_BSD_SRC=$_src has no sys/uvm_main.c and sys/linux/uvm_linux.c"
		else
			echo "skip no uvm-bsd checkout at $_src (set UVM_BSD_SRC to compare the declarations)"
		fi
	fi
fi
# planted: the commit and table checks catch each mistake
mkdir -p "$T/p"
printf 'Use uvm-bsd [6392d6e](https://github.com/cloudbsdorg/uvm-bsd/commit/6392d6e) and also uvm-bsd abc1234 here.\n' > "$T/p/readme-bare.md"
printf 'verified at uvm-bsd 6392d6e\n' > "$T/p/audit-ok.md"
printf 'Use uvm-bsd [6392d6e](https://github.com/cloudbsdorg/uvm-bsd/commit/6392d6e).\n' > "$T/p/readme-ok.md"
printf 'verified at uvm-bsd 1111111\n' > "$T/p/audit-other.md"
printf 'no commits here\n' > "$T/p/readme-none.md"
printf 'Use uvm-bsd [6392d6e](https://github.com/cloudbsdorg/uvm-bsd/commit/1111111).\n' > "$T/p/readme-wrong-link.md"
[ -z "$(check_hashes "$T/p/readme-ok.md" "$T/p/audit-ok.md")" ] && ok "planted: linked commit and a matching audit pass" || fail "planted: correct commits are refused"
[ -n "$(check_hashes "$T/p/readme-bare.md" "$T/p/audit-ok.md")" ] && ok "planted: a bare commit is caught" || fail "planted: a bare commit passes"
[ -n "$(check_hashes "$T/p/readme-ok.md" "$T/p/audit-other.md")" ] && ok "planted: an audit commit the README does not link is caught" || fail "planted: an unlinked audit commit passes"
[ -n "$(check_hashes "$T/p/readme-none.md" "$T/p/audit-ok.md")" ] && ok "planted: a README without a commit link is caught" || fail "planted: a README without a commit link passes"
[ -n "$(check_hashes "$T/p/readme-wrong-link.md" "$T/p/audit-ok.md")" ] && ok "planted: a link whose text is not its target is caught" || fail "planted: a mismatched link passes"
mutate_table() {	# mutate_table <name> <sed expression>: the audit with its table changed
	sed "$2" "$AUDIT" > "$T/p/$1.md"
	[ -n "$(check_deps "$T/p/$1.md")" ] && ok "planted: $1 is caught" || fail "planted: $1 passes the table check"
}
if [ -r "$AUDIT" ]; then
mutate_table native-gains-linux '/^| `nvidia-uvm.ko` |/s/`nvidia`/`nvidia`, `linux64elf`/'
mutate_table native-loses-nvidia '/^| `nvidia-uvm.ko` |/s/`nvidia`//'
mutate_table bridge-loses-nvidia_uvm '/^| `nvidia-uvm-linux.ko` |/s/`nvidia_uvm`, //'
mutate_table bridge-gains-dependency '/^| `nvidia-uvm-linux.ko` |/s/`linux_common`/`linux_common`, `linuxkpi`/'
mutate_table table-removed '/uvm-deps:begin/,/uvm-deps:end/d'
mutate_table markers-only '/^| `/d'
mutate_table begin-marker-only '/uvm-deps:end/d'
mutate_table architecture-dropped 's/ (arm64)//'
# planted sources: the correct declarations match the table; a native module that also declares a Linux
# dependency differs on the native line only
mkdir -p "$T/p/src/sys/linux"
BRIDGE_DECLS='MODULE_DEPEND(nvidia_uvm_linux, nvidia_uvm, 1, 1, 1);
MODULE_DEPEND(nvidia_uvm_linux, linux64elf, 1, 1, 1);
MODULE_DEPEND(nvidia_uvm_linux, linux64, 1, 1, 1);
MODULE_DEPEND(nvidia_uvm_linux, linux_common, 1, 1, 1);'
printf '%s\n' "$BRIDGE_DECLS" > "$T/p/src/sys/linux/uvm_linux.c"
printf 'MODULE_DEPEND(nvidia_uvm, nvidia, 2, 2, 2);\n' > "$T/p/src/sys/uvm_main.c"
src_deps "$T/p/src" | sort > "$T/p/src.deps"
doc_deps "$AUDIT" | sort > "$T/p/doc.deps"
if diff "$T/p/src.deps" "$T/p/doc.deps" > /dev/null; then
	ok "planted: correct source declarations match the table"
else
	fail "planted: correct source declarations differ from the table"
fi
printf 'MODULE_DEPEND(nvidia_uvm, nvidia, 2, 2, 2);\nMODULE_DEPEND(nvidia_uvm, linux_common, 1, 1, 1);\n' > "$T/p/src/sys/uvm_main.c"
src_deps "$T/p/src" | sort > "$T/p/src.deps"
if diff "$T/p/src.deps" "$T/p/doc.deps" | grep -q '^< nvidia-uvm.ko linux_common nvidia$'; then
	ok "planted: a native Linux dependency in the sources is seen on the native line"
else
	fail "planted: a native Linux dependency in the sources is not seen"
fi
fi
# a missing document set must fail, not pass (the child run skips this block: UVM_DEP_DOC_SUBRUN)
if [ -z "${UVM_DEP_DOC_SUBRUN:-}" ]; then
	if UVM_DEP_DOC_SUBRUN=1 UVM_DEP_DOC_REPO=$T/empty sh "$0" > "$T/missing.out" 2>&1; then
		fail "an empty checkout passes"
	elif grep -q 'missing or unreadable' "$T/missing.out" && ! grep -q '^ok   README.md: no claim' "$T/missing.out"; then
		ok "an empty checkout fails and reports no clean file"
	else
		fail "an empty checkout failed for another reason; expected a 'missing or unreadable' line for each document and no 'ok   README.md: no claim' line; the child said:"
		sed 's/^/       /' "$T/missing.out"
	fi
fi

if [ "$FAILED" -eq 0 ]; then
	echo "uvm_dependency_doc_test.sh: PASS"
else
	echo "uvm_dependency_doc_test.sh: FAIL"
fi
exit "$FAILED"
