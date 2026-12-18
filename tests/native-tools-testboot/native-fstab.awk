# SPDX-License-Identifier: BSD-2-Clause
# rc.d/linux normally provides the devfs shm mountpoint before mountlate.
# Disable only the compatibility pseudo-filesystems in the disposable clone.
# check-be runs the same filter and requires an unchanged table.
/^[[:space:]]*#/ || NF == 0 { print; next }
{
	target = $2
	gsub(/\/+/, "/", target)
	sub(/\/$/, "", target)
	if ($3 == "linprocfs" || $3 == "linsysfs" ||
	    (target == "/compat/linux/dev" && $3 == "devfs") ||
	    (target == "/compat/linux/dev/shm" && $3 == "tmpfs") ||
	    (target == "/compat/linux/dev/fd" && $3 == "fdescfs"))
		print "# native test boot: " $0
	else
		print
}
