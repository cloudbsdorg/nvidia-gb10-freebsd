# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# Public symbols in the version map each have one nvkms(3) alias.
/^NVKMS_[0-9]+\.[0-9]+[[:space:]]+\{/ { versioned = 1; next }
/^}/ { versioned = 0 }
versioned && /^[[:space:]]+nvkms_[a-z_0-9]+;$/ {
	sub(/;$/, "", $1)
	if (!seen[$1]++)
		print $1
}
