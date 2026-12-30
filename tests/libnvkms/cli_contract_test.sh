#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause

cli=$1
scratch=$2
fail=0
check() {
	text=$1
	shift
	if "$@"; then
		printf 'ok %s\n' "$text"
	else
		printf 'FAIL %s\n' "$text"
		fail=1
	fi
}

"$cli" --help >"$scratch/cli-help"
check 'help requires explicit fake selection' grep -q 'fake requires explicit selection' "$scratch/cli-help"
if [ ! -e /dev/nvidia-modeset ]; then
	rc=0
	NVKMS_BACKEND= "$cli" --json >"$scratch/default-json" || rc=$?
	check 'empty backend environment uses the default real backend' test "$rc" -eq 1
	check 'missing default node is reported' grep -q 'missing /dev/nvidia-modeset' "$scratch/default-json"
	rc=0
	NVKMS_BACKEND=fake "$cli" --backend nvkms --json >"$scratch/explicit-real-json" || rc=$?
	check 'explicit real selection takes precedence over the fixture environment' test "$rc" -eq 1
	check 'explicit real failure gives a working fixture option' grep -q -- '--backend fake' "$scratch/explicit-real-json"
fi
sed '/^$/q' "$scratch/cli-help" >"$scratch/cli-synopsis"
check 'help synopsis names the backend option' grep -q -- '--backend' "$scratch/cli-synopsis"
rc=0
NVKMS_FAKE_FAIL=nogpu "$cli" --backend fake >"$scratch/empty-text" || rc=$?
check 'empty text inventory succeeds' test "$rc" -eq 0
check 'empty text inventory says there were no GPUs' grep -q 'No GPUs found' "$scratch/empty-text"

rc=0
"$cli" --device "$scratch/missing-node" --json >"$scratch/missing-custom" || rc=$?
check 'missing custom path fails' test "$rc" -eq 1
check 'missing custom path suggests checking the supplied path' grep -q 'check the requested device path' "$scratch/missing-custom"
rc=0
"$cli" --backend invalid-choice --json >"$scratch/unknown-backend" || rc=$?
check 'unknown command-line backend is a usage error' test "$rc" -eq 2
check 'unknown backend reports the registered choices' grep -q 'known: nvkms, fake' "$scratch/unknown-backend"
check 'unknown backend is named in the error' grep -q 'invalid-choice' "$scratch/unknown-backend"
rc=0
NVKMS_BACKEND=invalid-choice "$cli" --json >"$scratch/unknown-env" || rc=$?
check 'unknown environment backend is a runtime error' test "$rc" -eq 1
check 'invalid environment selection explains how to recover' grep -q 'unset NVKMS_BACKEND' "$scratch/unknown-env"
rc=0
"$cli" --backend '' --json >"$scratch/empty-backend" || rc=$?
check 'an explicitly empty backend is a usage error' test "$rc" -eq 2
check 'empty backend reports the registered choices' grep -q 'known: nvkms, fake' "$scratch/empty-backend"
long_name=$(printf '%04096d' 0)
rc=0
"$cli" --backend "$long_name" --json >"$scratch/long-backend" || rc=$?
check 'long command-line backend is a usage error' test "$rc" -eq 2
rc=0
NVKMS_BACKEND="$long_name" "$cli" --json >"$scratch/long-env" || rc=$?
check 'long environment backend is a runtime error' test "$rc" -eq 1
check 'long backend errors retain the registered choices and recovery' \
    python3 -I -c 'import json, sys
option, env = (json.load(open(path))["message"] for path in sys.argv[1:])
assert all("known: nvkms, fake" in msg for msg in (option, env))
assert "unset NVKMS_BACKEND" in env
' "$scratch/long-backend" "$scratch/long-env"

rc=0
NVKMS_BACKEND= "$cli" --device /dev/null >"$scratch/wrong-device-text" 2>&1 || rc=$?
check 'automatic selection attempts a custom device' test "$rc" -eq 1
check 'wrong device error describes the endpoint' grep -q 'resolve to the nvidia-modeset character device' "$scratch/wrong-device-text"

rc=0
NVKMS_FAKE_FAIL=connector "$cli" --backend fake >"$scratch/partial-text" || rc=$?
check 'partial text returns failure' test "$rc" -eq 1
check 'partial text retains the successful GPU display' grep -q 'fake gpu 1' "$scratch/partial-text"
"$cli" --backend fake >"$scratch/connector-text"
check 'first DisplayPort connector has an index' grep -q 'connector 0: DisplayPort' "$scratch/connector-text"
check 'second DisplayPort connector has an index' grep -q 'connector 1: DisplayPort' "$scratch/connector-text"
rc=0
NVKMS_FAKE_FAIL=free "$cli" --backend fake >"$scratch/free-text" 2>"$scratch/free-err" || rc=$?
check 'a refused release of the device handle is a failure of the run' test "$rc" -eq 1
check 'the refused release is named on standard error' grep -q 'did not release the device handle' "$scratch/free-err"
check 'what was read is still listed when the release is refused' grep -q 'fake gpu 1' "$scratch/free-text"
rc=0
NVKMS_FAKE_FAIL=free "$cli" --backend fake --json >"$scratch/free-json" 2>/dev/null || rc=$?
check 'a refused release keeps the JSON document whole and fails the run' python3 -I -c 'import json, sys; json.load(open(sys.argv[1]))' "$scratch/free-json"
check 'the JSON run with a refused release exits 1' test "$rc" -eq 1
exit "$fail"
