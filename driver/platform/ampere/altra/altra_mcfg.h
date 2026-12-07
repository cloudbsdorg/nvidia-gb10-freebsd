/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * altra_mcfg.h - the ACPI MCFG identification of an Ampere Altra system.
 * The memory-attribute policy (driver/core/memattr) takes the answer as a
 * parameter and names no platform.
 */
#ifndef _ALTRA_MCFG_H_
#define	_ALTRA_MCFG_H_

/*
 * altra_mcfg_is_altra - do the 6-byte OEM ID and 8-byte OEM table ID of an
 * ACPI table header (neither NUL terminated) identify an Ampere Altra or
 * Altra Max system?  OEM ID exactly "Ampere" and an OEM table ID starting
 * with "Altra" ("Altra   ", "AltraMax", ...): the same rule the kernel-side
 * Altra quirk of Track #1908 uses.  Callers pass the oem_id and
 * oem_table_id fields of an ACPI_TABLE_HEADER (or NUL-terminated copies -
 * only the first 6 and 5 bytes are read).
 *
 * Time:  O(1) - at most 11 byte comparisons.
 * Space: O(1).
 */
static __inline int
altra_mcfg_is_altra(const char oemid[6], const char oemtableid[8])
{
	static const char id[] = { 'A', 'm', 'p', 'e', 'r', 'e' };
	static const char pfx[] = { 'A', 'l', 't', 'r', 'a' };
	int i;

	for (i = 0; i < 6; i++)
		if (oemid[i] != id[i])
			return (0);
	for (i = 0; i < 5; i++)
		if (oemtableid[i] != pfx[i])
			return (0);
	return (1);
}

#endif /* !_ALTRA_MCFG_H_ */
