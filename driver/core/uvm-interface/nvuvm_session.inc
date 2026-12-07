/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvuvm_session.inc - sessions, callbacks registration and the GPU lifetime by UUID
 *
 * Part of nv-uvm-interface.c: it is included there, inside the one
 * translation unit, so the state stays static and the module exports the
 * same symbols.
 */
/* ---- 3.1 module lifetime ---- */

NV_STATUS nvUvmInterfaceSessionCreate(nvgpuSessionHandle_t *session, UvmPlatformInfo *platformInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);

    if (platformInfo != NULL) {
        memset(platformInfo, 0, sizeof(*platformInfo));
        platformInfo->atsSupported = NV_FALSE;
        platformInfo->confComputingEnabled = NV_FALSE;
    }
    status = rm_gpu_ops_create_session(sp, session);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfaceSessionDestroy(nvgpuSessionHandle_t session)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    (void)rm_gpu_ops_destroy_session(sp, session);
    NV_UVM_STACK_EXIT(sp);
}

NV_STATUS nvUvmInterfaceRegisterUvmCallbacks(const nv_uvm_events_t *ops)
{
    if (ops == NULL)
        return NV_ERR_INVALID_ARGUMENT;

    mtx_lock(&nv_uvm_mtx);
    if (nv_uvm_ops_installed) {
        mtx_unlock(&nv_uvm_mtx);
        return NV_ERR_IN_USE;
    }
    nv_uvm_ops = *ops;
    nv_uvm_ops_installed = NV_TRUE;
    mtx_unlock(&nv_uvm_mtx);
    return NV_OK;
}

/*
 * nvUvmInterfaceDeRegisterUvmOps - remove the table and wait until every
 * callback in progress on any CPU has returned (02 section 3.1).  The wait
 * is a bounded-step poll: callbacks are short (the top half schedules work
 * and returns), and nothing new can start once the flag is cleared.
 */
void nvUvmInterfaceDeRegisterUvmOps(void)
{
    mtx_lock(&nv_uvm_mtx);
    nv_uvm_ops_installed = NV_FALSE;
    memset(&nv_uvm_ops, 0, sizeof(nv_uvm_ops));
    mtx_unlock(&nv_uvm_mtx);

    while (atomic_load_acq_int(&nv_uvm_inflight) != 0)
        pause("uvmdrg", 1);
}

/* ---- 3.2 GPU lifetime by UUID ---- */

/*
 * nvUvmInterfaceRegisterGpu - find the RM device with this UUID, opening
 * each attached device (rm_init_adapter, so RM knows its UUID) and closing
 * the ones that do not match; the match keeps its open reference until
 * UnregisterGpu, and RM's external-kernel-client count is raised so the
 * device cannot be torn down under UVM.  Returns the PCI device and the
 * DMA window the OS layer recorded for it (02 section 6 item 2).
 * Time:  O(NV_MAX_DEVICES) device opens in the worst case.
 */
NV_STATUS nvUvmInterfaceRegisterGpu(const NvProcessorUuid *pUuid, nv_uvm_gpu_platform_info_t *info)
{
    struct nvidia_softc *sc;
    struct nv_uvm_gpu *g;
    nv_state_t *nv, *match = NULL;
    const NvU8 *raw;
    unsigned int i;
    NV_STATUS status = NV_ERR_GPU_UUID_NOT_FOUND;
    nvidia_stack_t *sp;

    if (pUuid == NULL || info == NULL)
        return NV_ERR_INVALID_ARGUMENT;

    NV_UMA_ZONE_ALLOC_STACK(sp);
    if (sp == NULL)
        return NV_ERR_NO_MEMORY;

    sx_xlock(&nv_uvm_reg_sx);

    for (i = 0; i < NV_MAX_DEVICES && match == NULL; i++) {
        sc = devclass_get_softc(nvidia_devclass, i);
        if (sc == NULL || sc->nv_state == NULL)
            continue;
        nv = sc->nv_state;
        if (nv->flags & NV_FLAG_CONTROL)
            continue;
        if (nvidia_open_dev(nv, NULL) != 0)
            continue;
        raw = rm_get_gpu_uuid_raw(sp, nv);
        if (raw != NULL && memcmp(raw, pUuid->uuid, sizeof(pUuid->uuid)) == 0) {
            match = nv;         /* keep the open reference */
            break;
        }
        nvidia_close_dev(nv, NULL);
    }

    if (match == NULL)
        goto out;

    mtx_lock(&nv_uvm_mtx);
    g = nv_uvm_gpu_find_locked(match);
    if (g == NULL) {
        for (i = 0; i < NV_MAX_DEVICES; i++) {
            if (nv_uvm_gpus[i].nv == NULL) {
                g = &nv_uvm_gpus[i];
                break;
            }
        }
    }
    if (g == NULL) {
        mtx_unlock(&nv_uvm_mtx);
        nvidia_close_dev(match, NULL);
        status = NV_ERR_INSUFFICIENT_RESOURCES;
        goto out;
    }
    if (g->nv == NULL) {
        g->nv = match;
        g->uuid = *pUuid;
        g->refs = 0;
    }
    g->refs++;
    mtx_unlock(&nv_uvm_mtx);

    status = rm_set_external_kernel_client_count(sp, match, NV_TRUE);
    if (status != NV_OK) {
        mtx_lock(&nv_uvm_mtx);
        if (--g->refs == 0)
            memset(g, 0, sizeof(*g));
        mtx_unlock(&nv_uvm_mtx);
        nvidia_close_dev(match, NULL);
        goto out;
    }

    sc = match->os_state;
    info->dev = sc->dev;
    info->dma_addressable_start = 0;
    info->dma_addressable_limit = sc->dma_mask;
    status = NV_OK;

out:
    sx_xunlock(&nv_uvm_reg_sx);
    NV_UMA_ZONE_FREE_STACK(sp);
    return status;
}

void nvUvmInterfaceUnregisterGpu(const NvProcessorUuid *pUuid)
{
    struct nv_uvm_gpu *g;
    nv_state_t *nv = NULL;
    nvidia_stack_t *sp;

    if (pUuid == NULL)
        return;

    NV_UMA_ZONE_ALLOC_STACK(sp);
    if (sp == NULL)
        return;

    sx_xlock(&nv_uvm_reg_sx);
    mtx_lock(&nv_uvm_mtx);
    g = nv_uvm_gpu_find_uuid_locked(pUuid);
    if (g != NULL) {
        nv = g->nv;
        if (--g->refs == 0)
            memset(g, 0, sizeof(*g));
    }
    mtx_unlock(&nv_uvm_mtx);

    if (nv != NULL) {
        (void)rm_set_external_kernel_client_count(sp, nv, NV_FALSE);
        nvidia_close_dev(nv, NULL);
    }
    sx_xunlock(&nv_uvm_reg_sx);
    NV_UMA_ZONE_FREE_STACK(sp);
}

/*
 * CPD-OFF -- one wrapper per RM gpu-ops entry point from here to the end of this part
 * all of the same shape by design (allocate a stack, call,
 * free, return): the repetition is the interface, not a copy to factor.
 */

NV_STATUS nvUvmInterfaceGetGpuInfo(const NvProcessorUuid *pUuid, const nvgpuClientInfo_t *pClientInfo,
                                   nvgpuInfo_t *pGpuInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_get_gpu_info(sp, pUuid, pClientInfo, pGpuInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceDeviceCreate(nvgpuSessionHandle_t session, const nvgpuInfo_t *pGpuInfo,
                                     const NvProcessorUuid *pUuid, nvgpuDeviceHandle_t *device,
                                     NvBool bCreateSmcPartition)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_device_create(sp, session, pGpuInfo, pUuid, device, bCreateSmcPartition);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfaceDeviceDestroy(nvgpuDeviceHandle_t device)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    (void)rm_gpu_ops_device_destroy(sp, device);
    NV_UVM_STACK_EXIT(sp);
}

NV_STATUS nvUvmInterfaceGetFbInfo(nvgpuDeviceHandle_t device, nvgpuFbInfo_t fbInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_get_fb_info(sp, device, fbInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceQueryCaps(nvgpuDeviceHandle_t device, nvgpuCaps_t caps)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_query_caps(sp, device, caps);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceAddressSpaceCreate(nvgpuDeviceHandle_t device, NvU64 vaBase, NvU64 vaSize,
                                           NvBool enableAts, nvgpuAddressSpaceHandle_t *vaSpace,
                                           nvgpuAddressSpaceInfo_t vaSpaceInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_address_space_create(sp, device, vaBase, vaSize, enableAts, vaSpace, vaSpaceInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfaceAddressSpaceDestroy(nvgpuAddressSpaceHandle_t vaSpace)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    (void)rm_gpu_ops_address_space_destroy(sp, vaSpace);
    NV_UVM_STACK_EXIT(sp);
}

NV_STATUS nvUvmInterfaceGetEccInfo(nvgpuDeviceHandle_t device, nvgpuEccInfo_t eccInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_get_ecc_info(sp, device, eccInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceGetNvlinkInfo(nvgpuDeviceHandle_t device, nvgpuNvlinkInfo_t nvlinkInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_get_nvlink_info(sp, device, nvlinkInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceGetPmaObject(nvgpuDeviceHandle_t device, void **pPma,
                                     const UvmPmaStatistics **pPmaPubStats)
{
    NV_STATUS status;
    UvmPmaStatistics *stats = NULL;
    NV_UVM_STACK_ENTER(sp);
    /* RM's signature spells the output as a pointer to a mutable pointer; UVM reads only */
    status = rm_gpu_ops_get_pma_object(sp, device, pPma, &stats);
    if (status == NV_OK && pPmaPubStats != NULL)
        *pPmaPubStats = stats;
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfacePmaRegisterEvictionCallbacks(void *pPma, nvPmaEvictPagesCallback evictPages,
                                                     nvPmaEvictRangeCallback evictRange, void *callbackData)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_pma_register_callbacks(sp, pPma, evictPages, evictRange, callbackData);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfacePmaUnregisterEvictionCallbacks(void *pPma)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    rm_gpu_ops_pma_unregister_callbacks(sp, pPma);
    NV_UVM_STACK_EXIT(sp);
}

NV_STATUS nvUvmInterfaceQueryCopyEnginesCaps(nvgpuDeviceHandle_t device, nvgpuCesCaps_t caps)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_query_ces_caps(sp, device, caps);
    NV_UVM_STACK_EXIT(sp);
    return status;
}


/* CPD-ON */
