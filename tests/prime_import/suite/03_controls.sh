#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# prime_import_test.sh, part 3 of 4: controls
# Sourced by prime_import_test.sh; not a program of its own.
#

# O5, a property of the script and not of a source file.
# R2: the ownership rule the KAPI relies on, in the pristine RM source.
check_rm_rule() {
	grep -Eq 'bUseParamsDirectly[[:space:]]*=[[:space:]]*\(pParamCopy->paramsSize == 0\) \|\| \(!bUserModeArgs\)' \
	    "$OGKMSRC/src/nvidia/src/kernel/rmapi/param_copy.c" || {
		echo "R2: rmapiParamsAcquire() no longer uses a kernel caller's parameters in place"; return; }
	grep -Eq 'bCopyInParams[[:space:]]*=[[:space:]]*pSecInfo->paramLocation == PARAM_LOCATION_USER' \
	    "$OGKMSRC/src/nvidia/src/kernel/rmapi/alloc_free.c" || {
		echo "R2: serverAllocApiCopyIn() copies a kernel caller's parameters"; return; }
}

check_script() {
	grep -q 'nv_pageimport.h' "$repo/scripts/prepare-tree.sh" || {
		echo "O5: scripts/prepare-tree.sh does not install nv_pageimport.h"; return; }
	grep -Eq 'common/inc/nv_pageimport\.h' "$repo/scripts/prepare-tree.sh" || {
		echo "O5: the core header is not installed into common/inc, which both modules include"; return; }
}

# --- the patched sources must pass ---------------------------------------
mkdir -p "$TMPD/good" "$TMPD/pristine"
if r=$(make_tree "$TMPD/good" 1) && [ -z "$r" ]; then
	mkdir -p "$TMPD/good/_core"; cp "$repo/driver/core/pageimport/nv_pageimport.h" "$TMPD/good/_core/"
	r=$(check_tree "$TMPD/good")
	[ -z "$r" ] && ok "the patched sources pass every check" || bad "patched sources: $r"
else
	bad "the patches do not apply: $r"
fi
# The order of the guard in the module file the kit stages (PRIME_KO: the staged nvidia-drm.ko, not a build
# tree): the sysinit words are read from the file, for both modules it declares.  The unload order is the reverse of the load order, so the guard must have the
# same subsystem and a strictly greater order than the driver module.
check_ko_order() {
	[ -n "${PRIME_KO:-}" ] || { echo SKIP; return; }
	[ -f "$PRIME_KO" ] || { echo "PRIME_KO is set to $PRIME_KO, which is not a file"; return; }
	python3 -I -B "$repo/tests/prime-import-testboot/ko_sysinit_order.py" --check "$PRIME_KO" > "$TMPD/ko-order.txt" 2>&1 || { echo "the staged nvidia-drm.ko: $(head -2 "$TMPD/ko-order.txt" | tr '\n' ' ')"; return; }
}
_pyt=$(python3 -I -B - "$repo/tests/prime-import-testboot/ko_sysinit_order.py" <<'PYT'
import importlib.util, sys
spec = importlib.util.spec_from_file_location("k", sys.argv[1])
k = importlib.util.module_from_spec(spec)
spec.loader.exec_module(k)
D, ANY, LAST = 0x3100000, 0xf000000, 0xfffffff
c = k.check
good = c([("nvidia_drm", D, ANY), ("nvidia_drm_pi_guard", D, LAST)]) is None
bad = [c([("nvidia_drm", D, ANY), ("nvidia_drm_pi_guard", D, ANY)]),
       c([("nvidia_drm", D, LAST), ("nvidia_drm_pi_guard", D, ANY)]),
       c([("nvidia_drm", D, ANY), ("nvidia_drm_pi_guard", D - 1, LAST)]),
       c([("nvidia_drm", D, ANY)]),
       c([("nvidia_drm_pi_guard", D, LAST)])]
print("ok" if good and all(bad) else "wrong: %r %r" % (good, bad))
PYT
)
[ "$_pyt" = ok ] && ok "the module order check accepts the guard after the driver and refuses an equal order, the reverse order, another subsystem and a missing module" || bad "the module order check: $_pyt"
r=$(check_ko_order)
case $r in
SKIP) echo "SKIP: PRIME_KO is not set: the unload order of the staged nvidia-drm.ko is not checked by this test (make-be.sh checks it before it clones, and the boot kit with kldstat -v). Set PRIME_KO=<staged nvidia-drm.ko> to run it." ;;
"") ok "the staged nvidia-drm.ko declares the guard in the same subsystem and with a greater order than the driver module (it loads last and unloads first)" ;;
*) bad "$r" ;;
esac
r=$(check_script)
[ -z "$r" ] && ok "prepare-tree.sh installs the core header" || bad "$r"
r=$(check_rm_rule)
[ -z "$r" ] && ok "the RM uses a kernel caller's allocation parameters in place (what pPagesTaken relies on)" || bad "$r"

# --- the control: the pristine sources must be flagged -------------------
make_tree "$TMPD/pristine" 0
r=$(check_tree "$TMPD/pristine")
[ -n "$r" ] && ok "control: the pristine sources are flagged ($r)" \
    || bad "control: the pristine sources passed - the checks cannot see the defect"

# --- mutants: each must be flagged ---------------------------------------
# mutant <name> <file under the tree> <sed script> [message]: with a message, the refusal must contain it (the
# layer that was meant to see the mutant is the one that does)
mutant() {
	_m="$TMPD/m-$1"
	rm -rf "$_m"
	cp -R "$TMPD/good" "$_m" || { bad "control $1: cannot copy the tree"; return; }
	sed -e "$3" "$TMPD/good/$2" > "$_m/$2"
	if cmp -s "$TMPD/good/$2" "$_m/$2"; then
		bad "control $1: the mutation changed nothing (stale test)"
		return
	fi
	r=$(check_tree "$_m")
	if [ -z "$r" ]; then
		bad "control: mutant $1 passed"
	else
		case $r in
		*"${4:-}"*) ok "control: mutant $1 is flagged ($r)" ;;
		*) bad "control: mutant $1 is flagged by another check than the one meant to see it ($4): $r" ;;
		esac
	fi
}

# ast_mutant <name> <file under the tree> <sed script> <message>: the AST check alone (the text checks are not
# run), on one mutated source; it must refuse with a message that contains <message>
ast_mutant() {
	_m="$TMPD/a-$1"
	rm -rf "$_m"
	cp -R "$TMPD/good" "$_m" || { bad "control ast $1: cannot copy the tree"; return; }
	sed -e "$3" "$TMPD/good/$2" > "$_m/$2"
	if cmp -s "$TMPD/good/$2" "$_m/$2"; then
		bad "control ast $1: the mutation changed nothing (stale test)"
		return
	fi
	r=$(gate_ast_both "$_m")
	case $r in
	*"$4"*) ok "control: the AST check refuses mutant $1 ($r)" ;;
	AST-OK) bad "control: the AST check passed mutant $1" ;;
	*) bad "control: the AST check refuses mutant $1 with another message than $4: $r" ;;
	esac
}

