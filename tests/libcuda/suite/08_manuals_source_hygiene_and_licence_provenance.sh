#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 8 of 14: manuals, source hygiene and licence provenance
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- manuals, source hygiene and licence provenance -----------------------
awk '
	/^struct thread_case \{/ { inside = 1; next }
	inside && /^};/ { exit }
	inside {
		sub(/;.*/, "")
		gsub(/^[ \t]+|[ \t]+$/, "")
		print $NF
	}
' "$T/api_test_threads.c" >"$W/thread-fields"
[ -s "$W/thread-fields" ]
rc=$?
expect_rc "thread_case fields were extracted for the unused-member check" "$rc" 0
unused=
while IFS= read -r member; do
	if ! grep -Eq "(tc->|[ab]\\.)${member}([^[:alnum:]_]|$)" "$T/api_test_threads.c"; then
		unused="$unused $member"
	fi
done <"$W/thread-fields"
[ -z "$unused" ]
rc=$?
expect_rc "every thread_case member is used${unused:+ (unused:$unused)}" "$rc" 0
for dead in active_only REGISTRY_RUNNING REGISTRY_DONE; do
	if grep -n "$dead" "$L"/cuda_registry*.c >"$W/registry-dead.out"; then
		cat "$W/registry-dead.out"
		bad "registry omits dead state or parameter: $dead"
	else
		ok "registry omits dead state or parameter: $dead"
	fi
done
if grep -nE '(->|\.)primary([^_[:alnum:]]|$)' "$L"/cuda_registry*.c \
    >"$W/registry-primary.out"; then
	cat "$W/registry-primary.out"
	bad "registry uses primary_state directly, without a redundant pointer"
else
	ok "registry uses primary_state directly, without a redundant pointer"
fi
# The registry state changes in cuInit only: the once body writes the data,
# and the completed state is published after the body has written it.
awk '/^registry_initialize_once\(void\)/{inside=1; next}
    inside && /^}/{exit} inside { print }' "$L"/cuda_registry*.c \
    >"$W/registry-once.body"
if grep -nE 'atomic_store[^;]*registry_state' "$W/registry-once.body" \
    >"$W/registry-once-store.out"; then
	cat "$W/registry-once-store.out"
	bad "the once body does not store the registry state"
else
	ok "the once body does not store the registry state"
fi
# The completed state is published with a release store once the data is
# written, and the state has an initializing phase between the two: a reader
# that sees the completed state sees the registry data as well.
awk '/^cuda_registry_initialize\(void\)/{inside=1; next}
    inside && /^}/{exit} inside { print }' "$L"/cuda_registry*.c \
    >"$W/registry-init.body"
grep -q 'REGISTRY_INITIALIZING' "$W/registry-init.body" &&
    grep -q 'memory_order_release' "$W/registry-init.body"
rc=$?
expect_rc "the completed registry state is published after the data" "$rc" 0
! grep -q 'Track #' "$SDK/cuda.h"
rc=$?
expect_rc "public header has no internal tracker labels" "$rc" 0
if grep -R -n 'this round' "$L" >"$W/process-labels.out"; then
	cat "$W/process-labels.out"
	bad "library comments have no process-specific round labels"
else
	ok "library comments have no process-specific round labels"
fi
python3 -I - "$L/man/libcuda.3" <<'PY'
import re, sys
source = open(sys.argv[1]).read()
text = re.sub(r"(?m)^\.[A-Z][a-z]?\s*", " ", source)
text = " ".join(text.split())
required = ("When no devices remain visible, cuInit returns CUDA_SUCCESS and "
    "cuDeviceGetCount reports zero. CUDA_ERROR_NO_DEVICE is not returned for "
    "an empty device set.")
if required not in text:
    raise SystemExit("missing explicit empty-system success documentation")
if "matching the public CUDA environment-variable contract" in text:
    raise SystemExit("visibility documentation overclaims public compatibility")
PY
rc=$?
expect_rc "empty visibility success is documented without a compatibility overclaim" "$rc" 0
# The device limit is a policy about the visible set: the manual, the
# internal comment and the code must say the same thing.
python3 -I - "$L/man/libcuda.3" <<'PY'
import re, sys
source = open(sys.argv[1]).read()
text = re.sub(r"(?m)^\.[A-Z][a-z]?\s*", " ", source)
text = " ".join(text.split())
required = (
    "The limit counts the visible devices, the selected ones.",
    "A provider may report more devices than the limit",
    "Without a filter the visible set is every provider device",
    "A visibility list that selects more devices than the limit is an invalid value")
for part in required:
    if part not in text:
        raise SystemExit("missing device-limit policy text: " + part)
PY
rc=$?
expect_rc "the manual states the device limit in terms of the visible set" "$rc" 0
grep -q 'visible devices, the selected ones' "$L/cuda_internal.h" &&
    grep -q 'a buffer' "$L/cuda_internal.h"
rc=$?
expect_rc "the internal comment states the same device-limit policy" "$rc" 0
python3 -I - "$L/man/libcuda.3" <<'PY'
import re, sys
source = open(sys.argv[1]).read()
text = re.sub(r"(?m)^\.[A-Z][a-z]?\s*", " ", source)
text = " ".join(text.split())
if "process-independent" in text:
    raise SystemExit("the manual still calls the native queries process-independent")
required = (
    "These cuda-native extensions do not initialize a provider.",
    "reads the calling process's environment when it is called",
    "Provider and profile table membership is fixed by the loaded library")
for part in required:
    if part not in text:
        raise SystemExit("missing native-query documentation: " + part)
PY
rc=$?
expect_rc "the native extension queries are documented as environment-dependent" "$rc" 0
missing=
while IFS= read -r name; do
	if ! grep -qE "\.Fn[[:space:]]+${name}([^_[:alnum:]]|\$)" \
	    "$L/man/libcuda.3"; then
		missing="$missing $name"
	fi
done <"$W/map-exports.sorted"
[ -z "$missing" ]
rc=$?
expect_rc "every exported function has a .Fn entry in libcuda.3${missing:+ (missing:$missing)}" "$rc" 0
# The renamed provider query: the new name is exported and declared, and the
# old name is gone from the header, the version map and the exports.
grep -q 'cudaNativeProviderTakesFakeProfiles' "$SDK/cuda.h"
rc=$?
expect_rc "the header declares the renamed provider query" "$rc" 0
if grep -q 'cudaNativeProviderTakesProfiles' "$SDK/cuda.h" "$L/Version.map" \
    "$W/nm.out" >"$W/old-name.out" 2>&1; then
	cat "$W/old-name.out"
	bad "the old provider query name is gone from the header, the map and the exports"
else
	ok "the old provider query name is gone from the header, the map and the exports"
fi
grep -q 'cudaNativeProviderTakesFakeProfiles' "$W/nm.out"
rc=$?
expect_rc "the renamed provider query is exported" "$rc" 0
