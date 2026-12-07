/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvuvm_peers.inc - the physical memory allocator, peers and access counters
 *
 * Part of nv-uvm-interface.c: it is included there, inside the one
 * translation unit, so the state stays static and the module exports the
 * same symbols.
 */

/* CPD-OFF -- RM gpu-ops wrappers of the same shape by design, to the end of this part */
/* ---- 3.9 the physical memory allocator ---- */

NV_STATUS nvUvmInterfacePmaAllocPages(void *pPma, NvLength pageCount, NvU64 pageSize,
                                      nvgpuPmaAllocationOptions_t pPmaAllocOptions, NvU64 *pPages)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_pma_alloc_pages(sp, pPma, pageCount, pageSize, pPmaAllocOptions, pPages);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfacePmaPinPages(void *pPma, NvU64 *pPages, NvLength pageCount, NvU64 pageSize, NvU32 flags)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_pma_pin_pages(sp, pPma, pPages, pageCount, pageSize, flags);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfacePmaFreePages(void *pPma, NvU64 *pPages, NvLength pageCount, NvU64 pageSize, NvU32 flags)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    (void)rm_gpu_ops_pma_free_pages(sp, pPma, pPages, pageCount, pageSize, flags);
    NV_UVM_STACK_EXIT(sp);
}

/* ---- 3.10 peers and access counters ---- */

NV_STATUS nvUvmInterfaceP2pObjectCreate(nvgpuDeviceHandle_t device1, nvgpuDeviceHandle_t device2,
                                        NvHandle *hP2pObject)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_p2p_object_create(sp, device1, device2, hP2pObject);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfaceP2pObjectDestroy(nvgpuSessionHandle_t session, NvHandle hP2pObject)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    rm_gpu_ops_p2p_object_destroy(sp, session, hP2pObject);
    NV_UVM_STACK_EXIT(sp);
}

NV_STATUS nvUvmInterfaceGetP2PCaps(nvgpuDeviceHandle_t device1, nvgpuDeviceHandle_t device2,
                                   nvgpuP2PCapsParams_t p2pCapsParams)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_get_p2p_caps(sp, device1, device2, p2pCapsParams);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceInitAccessCntrInfo(nvgpuDeviceHandle_t device, nvgpuAccessCntrInfo_t pAccessCntrInfo,
                                           NvU32 accessCntrIndex)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_init_access_cntr_info(sp, device, pAccessCntrInfo, accessCntrIndex);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceDestroyAccessCntrInfo(nvgpuDeviceHandle_t device, nvgpuAccessCntrInfo_t pAccessCntrInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_destroy_access_cntr_info(sp, device, pAccessCntrInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceEnableAccessCntr(nvgpuDeviceHandle_t device, nvgpuAccessCntrInfo_t pAccessCntrInfo,
                                         const nvgpuAccessCntrConfig_t *pAccessCntrConfig)
{
    NV_STATUS status;
    nvgpuAccessCntrConfig_t config = *pAccessCntrConfig;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_enable_access_cntr(sp, device, pAccessCntrInfo, &config);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

NV_STATUS nvUvmInterfaceDisableAccessCntr(nvgpuDeviceHandle_t device, nvgpuAccessCntrInfo_t pAccessCntrInfo)
{
    NV_STATUS status;
    NV_UVM_STACK_ENTER(sp);
    status = rm_gpu_ops_disable_access_cntr(sp, device, pAccessCntrInfo);
    NV_UVM_STACK_EXIT(sp);
    return status;
}

void nvUvmInterfaceReportFatalError(NV_STATUS error)
{
    NV_UVM_STACK_ENTER_VOID(sp);
    rm_gpu_ops_report_fatal_error(sp, error);
    NV_UVM_STACK_EXIT(sp);
}

/* CPD-ON */
