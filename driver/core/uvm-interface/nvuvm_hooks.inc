/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvuvm_hooks.inc - the module hooks: init, exit, the interrupt top half, suspend and resume
 *
 * Part of nv-uvm-interface.c: it is included there, inside the one
 * translation unit, so the state stays static and the module exports the
 * same symbols.
 */
/* ---- module lifetime hooks ---- */

void nv_uvm_glue_init(void)
{
    mtx_init(&nv_uvm_mtx, "nvidia_uvm_glue", NULL, MTX_DEF);
    sx_init(&nv_uvm_reg_sx, "nvidia_uvm_reg");
    memset(nv_uvm_gpus, 0, sizeof(nv_uvm_gpus));
    nv_uvm_ops_installed = NV_FALSE;
}

void nv_uvm_glue_exit(void)
{
    sx_destroy(&nv_uvm_reg_sx);
    mtx_destroy(&nv_uvm_mtx);
}

NvBool nv_uvm_callbacks_installed(void)
{
    NvBool installed;

    mtx_lock(&nv_uvm_mtx);
    installed = nv_uvm_ops_installed;
    mtx_unlock(&nv_uvm_mtx);
    return installed;
}

/*
 * nv_uvm_gpu_find_locked - the table slot for a device, or NULL.
 * Time:  O(NV_MAX_DEVICES).  Space: O(1).  Caller holds nv_uvm_mtx.
 */
static struct nv_uvm_gpu *nv_uvm_gpu_find_locked(nv_state_t *nv)
{
    unsigned int i;

    for (i = 0; i < NV_MAX_DEVICES; i++) {
        if (nv_uvm_gpus[i].nv == nv)
            return &nv_uvm_gpus[i];
    }
    return NULL;
}

static struct nv_uvm_gpu *nv_uvm_gpu_find_uuid_locked(const NvProcessorUuid *pUuid)
{
    unsigned int i;

    for (i = 0; i < NV_MAX_DEVICES; i++) {
        if (nv_uvm_gpus[i].nv != NULL &&
            memcmp(nv_uvm_gpus[i].uuid.uuid, pUuid->uuid, sizeof(pUuid->uuid)) == 0)
            return &nv_uvm_gpus[i];
    }
    return NULL;
}

/*
 * nv_uvm_isr_top_half - run UVM's top half for a GPU (02 section 5).  Called
 * from nvidia_intr() before rm_isr(), and from nv_schedule_uvm_isr().  The
 * callback runs outside the mutex and is counted so DeRegisterUvmOps can
 * wait for it; the UUID is copied first so the table may change meanwhile.
 * Time:  O(NV_MAX_DEVICES) for the lookup, then the callback.
 */
NV_STATUS nv_uvm_isr_top_half(nv_state_t *nv)
{
    NV_STATUS (*top_half)(const NvProcessorUuid *);
    struct nv_uvm_gpu *g;
    NvProcessorUuid uuid;
    NV_STATUS status;

    mtx_lock(&nv_uvm_mtx);
    if (!nv_uvm_ops_installed || nv_uvm_ops.isrTopHalf == NULL) {
        mtx_unlock(&nv_uvm_mtx);
        return NV_ERR_NO_INTR_PENDING;
    }
    g = nv_uvm_gpu_find_locked(nv);
    if (g == NULL) {
        mtx_unlock(&nv_uvm_mtx);
        return NV_ERR_NO_INTR_PENDING;
    }
    uuid = g->uuid;
    top_half = nv_uvm_ops.isrTopHalf;
    atomic_add_int(&nv_uvm_inflight, 1);
    mtx_unlock(&nv_uvm_mtx);

    status = top_half(&uuid);

    atomic_subtract_int(&nv_uvm_inflight, 1);
    return status;
}

/*
 * nv_uvm_call_uuid_cb - run one of the UUID-taking callbacks (drain/resume
 * P2P) if a table is installed; NV_ERR_NOT_SUPPORTED otherwise.
 */
static NV_STATUS nv_uvm_call_uuid_cb(size_t member_offset, const NvProcessorUuid *pUuid)
{
    NV_STATUS (*cb)(const NvProcessorUuid *);
    NV_STATUS status;

    mtx_lock(&nv_uvm_mtx);
    if (!nv_uvm_ops_installed) {
        mtx_unlock(&nv_uvm_mtx);
        return NV_ERR_NOT_SUPPORTED;
    }
    cb = *(NV_STATUS (**)(const NvProcessorUuid *))((char *)&nv_uvm_ops + member_offset);
    if (cb == NULL) {
        mtx_unlock(&nv_uvm_mtx);
        return NV_ERR_NOT_SUPPORTED;
    }
    atomic_add_int(&nv_uvm_inflight, 1);
    mtx_unlock(&nv_uvm_mtx);
    status = cb(pUuid);
    atomic_subtract_int(&nv_uvm_inflight, 1);
    return status;
}

static NV_STATUS nv_uvm_call_void_cb(size_t member_offset)
{
    NV_STATUS (*cb)(void);
    NV_STATUS status;

    mtx_lock(&nv_uvm_mtx);
    if (!nv_uvm_ops_installed) {
        mtx_unlock(&nv_uvm_mtx);
        return NV_OK;
    }
    cb = *(NV_STATUS (**)(void))((char *)&nv_uvm_ops + member_offset);
    if (cb == NULL) {
        mtx_unlock(&nv_uvm_mtx);
        return NV_OK;
    }
    atomic_add_int(&nv_uvm_inflight, 1);
    mtx_unlock(&nv_uvm_mtx);
    status = cb();
    atomic_subtract_int(&nv_uvm_inflight, 1);
    return status;
}

NV_STATUS nv_uvm_suspend(void)
{
    return nv_uvm_call_void_cb(offsetof(nv_uvm_events_t, suspend));
}

NV_STATUS nv_uvm_resume(void)
{
    return nv_uvm_call_void_cb(offsetof(nv_uvm_events_t, resume));
}

/*
 * The hooks RM itself calls (declared in nv.h): osQueueMMUFaultHandler ->
 * nv_schedule_uvm_isr when RM's interrupt service finds UVM-owned work;
 * osQueueDrainP2PHandler / resume for NVLink error recovery.
 */
void NV_API_CALL nv_schedule_uvm_isr(nv_state_t *nv)
{
    (void)nv_uvm_isr_top_half(nv);
}

NV_STATUS NV_API_CALL nv_schedule_uvm_drain_p2p(NvU8 *pUuid)
{
    return nv_uvm_call_uuid_cb(offsetof(nv_uvm_events_t, drainP2P),
                               (const NvProcessorUuid *)pUuid);
}

void NV_API_CALL nv_schedule_uvm_resume_p2p(NvU8 *pUuid)
{
    (void)nv_uvm_call_uuid_cb(offsetof(nv_uvm_events_t, resumeP2P),
                              (const NvProcessorUuid *)pUuid);
}

