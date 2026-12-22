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
	grep -F -e "$BRIDGE_MODULE" "$1" | grep -i -e 'optional' | grep -v -i -E 'not optional|non-optional' | grep -q .
}

README=$REPO/README.md
AUDIT=$REPO/docs/LINUX-DEPENDENCY-AUDIT.md

for f in "$README" "$AUDIT"; do
	n=${f#"$REPO"/}
	if [ ! -r "$f" ]; then
		fail "$n is missing or unreadable"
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
	if grep -E 'Linux (CUDA )?binar' "$README" | grep -F -e "$BRIDGE_MODULE" | grep -q .; then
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
# the uvm-bsd commits named in the README are links, so a reader can tell what "or later" means
if [ -r "$README" ]; then
	# remove each link whose text is the hash of its own target; a hash left over is bare or wrongly linked
	_doc=$(cat "$README")
	_hashes=$(grep -o "uvm-bsd/commit/[0-9a-f]*" "$README" | sed "s#.*/##" | sort -u)
	for _h in $_hashes; do
		_doc=$(printf '%s\n' "$_doc" | sed "s#\[$_h\](https://github\.com/cloudbsdorg/uvm-bsd/commit/$_h)##g")
	done
	if [ -z "$_hashes" ]; then
		fail "README.md: names no uvm-bsd commit link"
	elif printf '%s\n' "$_doc" | grep -E -q "$(printf '%s' "$_hashes" | tr '\n' '|' | sed 's/|$//')"; then
		fail "README.md: a uvm-bsd commit is named without a link to it"
	else
		ok "README.md: every uvm-bsd commit it names is a link"
	fi
fi
# the commit the audit says it verified at is one the README links
if [ -r "$README" ] && [ -r "$AUDIT" ]; then
	_verified=$(sed -n 's/.*verified at uvm-bsd \([0-9a-f]\{7\}\).*/\1/p' "$AUDIT" | sort -u)
	if [ -n "$_verified" ] && printf '%s\n' "$_hashes" | grep -q -F -x "$_verified"; then
		ok "the audit's verified-at commit ($_verified) is linked in the README"
	else
		fail "the audit's verified-at commit (${_verified:-none found}) is not one the README links"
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
