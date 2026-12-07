/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvga_init.inc - the rules in force at attach and the teardown
 *
 * Part of nvga_glue.c: it is included there, inside the one translation
 * unit, so the state stays static and the module exports the same symbols.
 */
/*
 * nvga_init - the rules in force: the group that owns the RM nodes and the
 * host root's right to use every GPU.  Called when the driver attaches,
 * before any client can ask for a GPU.
 *
 * The lock is made here, before it is used: a lock that is used before it
 * is made is not a lock.
 */
void
nvga_init(void)
{
	if (nvga_ready)
		return;
	mtx_init(&nvga_mtx, "nvga", NULL, MTX_DEF);
	sx_init(&nvga_stamp_sx, "nvga stamp");
	nvga_osd_slot = osd_jail_register(NULL, NULL);
	nvga_ready = 1;
	mtx_lock(&nvga_mtx);
	nvga_rules.node_gid = (uint32_t)nvga_device_gid();
	nvga_rules.allow_root = 1;
	nvga_rules.njails = 0;
	mtx_unlock(&nvga_mtx);
	if (NVGA_KERNEL_ACCOUNTING)
		printf("nvidia: GPU wired memory is charged to the kernel's "
		    "accounting (memorylocked): rctl(8) rules apply\n");
	else
		printf("nvidia: built without RACCT: rctl(8) memorylocked rules "
		    "do not apply to GPU memory; hw.nvidia.gpu_wired_limit "
		    "still does; rebuild with NVGA_RACCT=yes for a kernel "
		    "with options RACCT\n");
}

/*
 * nvga_fini - the state of the check and of the accounting is gone with the
 * driver.  The clients and the charges that are still held are given back,
 * and the lock is destroyed.
 *
 * It is called when the driver unloads, after the control device has been
 * found closed and the RM has shut down: no client and no sysctl is in
 * flight.  The calls that could still arrive find the state not ready and
 * change nothing.
 */
void
nvga_fini(void)
{
	struct nvga_charge *ch, *list;
	struct ucred *cred;
	int i, j;

	if (!nvga_ready)
		return;
	mtx_lock(&nvga_mtx);
	nvga_ready = 0;
	list = nvga_charges;
	nvga_charges = NULL;
	memset(nvga_uid_totals, 0, sizeof(nvga_uid_totals));
	memset(nvga_jail_totals, 0, sizeof(nvga_jail_totals));
	nvga_wired_total = 0;
	nvga_wired_limit = 0;
	nvga_wired_total_limit = 0;
	nvga_denied_attaches = 0;
	nvga_refused_allocs = 0;
	nvga_max_clients = NVGA_MAX_CLIENTS;
	memset(&nvga_log_last, 0, sizeof(nvga_log_last));
	nvga_log_count = 0;
	mtx_unlock(&nvga_mtx);

	/* the clients: one record at a time, the credential freed unlocked */
	for (i = 0; i < NVGA_MAX_UNITS; i++) {
		for (j = 0; j < NVGA_MAX_CLIENTS; j++) {
			mtx_lock(&nvga_mtx);
			cred = nvga_clients[i][j].cred;
			nvga_clients[i][j].owner = NULL;
			nvga_clients[i][j].cred = NULL;
			mtx_unlock(&nvga_mtx);
			if (cred != NULL)
				crfree(cred);
		}
	}
	mtx_destroy(&nvga_mtx);
	if (nvga_osd_slot != 0)
		osd_jail_deregister(nvga_osd_slot);
	nvga_osd_slot = 0;
	sx_destroy(&nvga_stamp_sx);

	while ((ch = list) != NULL) {
		list = ch->next;
		if (ch->cred != NULL) {
#ifdef RACCT
			racct_sub_cred(ch->cred, RACCT_MEMLOCK, ch->bytes);
#endif
			crfree(ch->cred);
		}
		free(ch, M_NVIDIA);
	}
}
