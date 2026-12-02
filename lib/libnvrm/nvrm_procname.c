/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_procname.c - the names of the processes the monitor lists, kept from
 * the time the library enumerated.
 */
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/user.h>

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_internal.h"

/*
 * The names of the processes, read once when the library enumerates: the
 * tools enter capability mode after that, and in capability mode neither
 * procfs nor the process sysctl can be read.  The snapshot is what names a
 * process later; a process that started after it falls back to procfs, which
 * works outside capability mode.
 */
static struct {
	pthread_mutex_t	lock;
	struct name_entry {
		int32_t	pid;
		char	name[MAXCOMLEN + 1];
	} *entries;
	size_t		count;
} names = { .lock = PTHREAD_MUTEX_INITIALIZER };

void
nvrm_monitor_names_snapshot(void)
{
	int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC };
	struct kinfo_proc *kp;
	struct name_entry *entries;
	size_t len = 0, i, n;
	int try;

	/* Processes may start between the size and the read: the read then
	 * answers ENOMEM, and the size is taken again. */
	for (try = 0; ; try++) {
		if (sysctl(mib, 3, NULL, &len, NULL, 0) != 0 || len == 0)
			return;
		len += len / 8 + sizeof(*kp);
		kp = malloc(len);
		if (kp == NULL)
			return;
		if (sysctl(mib, 3, kp, &len, NULL, 0) == 0)
			break;
		free(kp);
		if (errno != ENOMEM || try == 4)
			return;
	}
	n = len / sizeof(*kp);
	entries = calloc(n != 0 ? n : 1, sizeof(*entries));
	if (entries == NULL) {
		free(kp);
		return;
	}
	for (i = 0; i < n; i++) {
		entries[i].pid = kp[i].ki_pid;
		strlcpy(entries[i].name, kp[i].ki_comm,
		    sizeof(entries[i].name));
	}
	free(kp);
	pthread_mutex_lock(&names.lock);
	free(names.entries);
	names.entries = entries;
	names.count = n;
	pthread_mutex_unlock(&names.lock);
}

int
nvrm_procname_lookup(int32_t pid, char *buf, size_t len)
{
	size_t i;
	int found = 0;

	pthread_mutex_lock(&names.lock);
	for (i = 0; i < names.count; i++)
		if (names.entries[i].pid == pid) {
			snprintf(buf, len, "%s", names.entries[i].name);
			found = 1;
			break;
		}
	pthread_mutex_unlock(&names.lock);
	return (found);
}
