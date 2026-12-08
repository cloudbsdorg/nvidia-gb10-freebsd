#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 3 of 13: source mutants
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- source mutants: a wrong core must make a test fail ----------------------
mutant() {	# mutant NAME FILE SED-EXPR TEST(core_test|rm_test|version_test)
	MD=$W/mutsrc.$1
	rm -rf "$MD"; mkdir -p "$MD"; libcopy "$L" "$MD" || { bad "mutant $1: the library copy failed"; return; }
	# FILE: a path under the library or a unique basename; several joined by + (the edit
	# is made in each, and has to change each)
	for _f in $(printf '%s' "$2" | tr + ' '); do
		_p=$(libfind "$MD" "$_f"); _rc=$?
		case $_rc in
		1) bad "mutant $1: no file $_f in the library"; return ;;
		2) bad "mutant $1: several files are called $_f: name the path"; return ;;
		esac
		cp "$_p" "$_p.orig"
		sed -i '' "$3" "$_p"
		if cmp -s "$_p" "$_p.orig"; then bad "mutant $1: the edit did not apply to $_f"; return; fi
	done
	MUTSRC=$(libsrc "$MD")
	if [ "$4" = version_test ]; then MUTSRC=; fi
	if [ "$4" = chip_test ]; then MUTSRC="$MUTSRC $T/fixtures/chip_fixture.c"; fi
	cc -pthread -I"$MD" -I"$MD/include" -I"$T" -I"$T/fixtures" -I"$L/../cuda-native/fatbin" -std=gnu11 -w -DNVRM_FAULT_INJECT -I$OGKM/src/common/sdk/nvidia/inc -I$OGKM/src/common/sdk/nvidia/inc/ctrl -I$OGKM/src/nvidia/arch/nvalloc/unix/include -o "$MD/t" "$T/$4.c" $MUTSRC >"$MD/cc.log" 2>&1 || { bad "mutant $1: does not compile"; return; }
	# a mutant that hangs the test is killed too: the deadline ends it
	timeout 300 "$MD/t" >/dev/null 2>&1
	if [ $? -ne 0 ]; then ok "mutant killed: $1"; else bad "mutant SURVIVED: $1"; fi
}
mutant dup-appended-row nvrm_fields.c 's/F("versions", gsp_firmware, NVRM_K_VERSION, "GSP firmware version"),/&	F("versions", gsp_firmware, NVRM_K_VERSION, "GSP firmware version"),/' core_test
mutant nfields-1-0-low nvrm_support.h 's/^#define NVRM_NFIELDS_1_0.*/#define NVRM_NFIELDS_1_0	29/' core_test
mutant sm-shift nvrm_query.c 's/>>= 8;/>>= 7;/' core_test
mutant sm-mask nvrm_query.c 's/&= 0xff;/\&= 0x7f;/' core_test
mutant compute-table-minor gb20x.c 's/COMPUTE(GB200, GB206, 12, 0)/COMPUTE(GB200, GB206, 12, 1)/' core_test
mutant compute-raw-fallback nvrm_query.c 's/nvrm_core_unavail(&info->compute_capability_minor, reason,/if (reason == NVRM_R_FAMILY_UNKNOWN) { nvrm_core_avail(\&info->compute_capability_major, raw_sm.value >> 8, NVRM_S_DERIVED); nvrm_core_avail(\&info->compute_capability_minor, raw_sm.value \& 0xff, NVRM_S_DERIVED); } else nvrm_core_unavail(\&info->compute_capability_minor, reason,/' core_test
mutant version-overflow include/nvrm/nvrm_version.h 's/value > (UINT32_MAX - (uint32_t)d) \/ base/0/' version_test
mutant version-width include/nvrm/nvrm_version.h 's/out->width\[out->nparts\] = (uint8_t)width/out->width[out->nparts] = 1/' version_test
mutant version-suffix include/nvrm/nvrm_version.h 's/if (\*p == .-. || \*p == .+.) {/if (0) {/' version_test
mutant version-banner-parts include/nvrm/nvrm_version.h 's/out->nparts >= 2/out->nparts >= 1/' version_test
mutant version-long-input include/nvrm/nvrm_version.h 's/if (s\[i\] != .\\0. || (base != 10/if (0 || (base != 10/' version_test
mutant vbios-byte-order nvrm_rm_ops_priv.h 's/BIOS_REV_BYTE_BITS \* (BIOS_REV_BYTES - 1 - n)/BIOS_REV_BYTE_BITS * n/' rm_test
mutant vbios-base10 nvrm_family.c 's/NVRM_SP_VBIOS, 16/NVRM_SP_VBIOS, 10/' core_test
mutant gsp-bvalid nvrm_rm_prop.c 's/if (!gsp.bValid)/if (0)/' rm_test
mutant vram-scale nvrm_family.c 's/NVRM_P_VRAM_KB, 0, 1024)/NVRM_P_VRAM_KB, 0, 1000)/' core_test
mutant chip-id nvrm_query.c 's/info->architecture.value +/info->architecture.value |/' core_test
mutant sm-count nvrm_query.c 's/tpcs \* per_tpc/tpcs + per_tpc/' core_test
mutant tpc-popcount nvrm_query.c 's/tpcs += __builtin_popcountll(tpc_mask)/tpcs += 1/' core_test
mutant family-order nvrm_family.c 's/if (gpfifo \&\& compute)/if (gpfifo || compute)/' core_test
mutant page-cap nvrm_family.c 's/fam->page_sizes\[i\] <= info->max_page_size.value/fam->page_sizes[i] >= info->max_page_size.value/' core_test
mutant decorator-source nvrm_family.c 's/d->caps\[i\].value != 0, NVRM_S_BOARD/d->caps[i].value != 0, NVRM_S_RM/' core_test
mutant decorator-vendor nvrm_family.c 's/d->subsystem_vendor != info->pci_subsystem_vendor.value ||/0 ||/' core_test
mutant unavail-value nvrm_query.c 's/f->value = 0;/f->value = 1;/' core_test
mutant unavail-reason nvrm_query.c 's/f->reason = reason;/f->reason = 0;/' core_test
mutant issetugid nvrm.c 's/if (!tainted)/if (1)/' core_test
mutant json-available nvrm_json.c 's/"available\\":true,\\"value\\":%ju/"available\\":false,\\"value\\":%ju/' core_test
mutant chip-order nvrm_chip.c 's/chips\[nchips++\] = extras\[i - 1\];/chips[nchips++] = extras[nextras - i];/' chip_test
mutant chip-empty-group nvrm_chip.c 's/if (a->count == 0 || a->architecture != architecture)/if (a->architecture != architecture)/' chip_test
mutant chip-rows-overflow nvrm_chip.c 's/chip->nfamilies > NVRM_CHIP_FAMILIES_MAX - nfamily_rows/nfamily_rows + chip->nfamilies > NVRM_CHIP_FAMILIES_MAX/' chip_test
mutant chip-same-arch nvrm_chip.c 's/chips\[i\]->chipset.count != 0 \&\&/0 \&\&/' chip_test
mutant chip-null nvrm_chip.c 's/if (chip == NULL || /if (/' chip_test
mutant cap-rights nvrm_cap.c 's/CAP_IOCTL, CAP_EVENT/CAP_IOCTL, CAP_EVENT, CAP_MMAP_RW/' cap_test
mutant rm-subsys nvrm_rm_prop.c 's/pci_id_low(b.pciSubSystemId)/pci_id_high(b.pciSubSystemId)/' rm_test
mutant rm-bar1 nvrm_rm_prop.c 's/NV2080_CTRL_FB_INFO_INDEX_BAR1_SIZE/NV2080_CTRL_FB_INFO_INDEX_RAM_SIZE/' rm_test
mutant rm-strict nvrm_rm_open.c 's/NV_RM_API_VERSION_CMD_STRICT/NV_RM_API_VERSION_CMD_RELAXED/' rm_test
mutant rm-order nvrm_rm_priv.h 's/NV_ESC_CHECK_VERSION_STR, \\/NV_ESC_CARD_INFO, \\/' rm_test
mutant rm-device nvrm_rm_gpu.c 's/rm_alloc(be, g->device, \&g->subdevice/rm_alloc(be, be->client, \&g->subdevice/' rm_test
mutant rm-reply nvrm_rm_osinfo.c+nvrm_rm_open.c 's/v.reply != NV_RM_API_VERSION_REPLY_RECOGNIZED/0/' rm_test
mutant rm-pci-check nvrm_rm_prop.c 's/pci_id_low(b.pciDeviceId) != g->card.pci_info.vendor_id/0/' rm_test
mutant rm-classes-max nvrm_rm.c 's/lim = max < /lim = 1000 < /' rm_test
# the class list of the device: a list of 64 cut the channel's class, and
# an RM that claims more classes than the control holds must be refused
mutant rm-classes-cap nvrm_rm_priv.h 's/classes\[NV0080_CTRL_GPU_CLASSLIST_MAX_SIZE\]/classes[64]/' rm_mem_test
mutant rm-classes-over nvrm_rm.c 's/if (c.numClasses > NV0080_CTRL_GPU_CLASSLIST_MAX_SIZE)/if (0)/' rm_test
mutant rm-classes-chan-over nvrm_rm_chan_client.c 's/if (p.numClasses > nitems(c->classes))/if (0)/' rm_mem_test
mutant json-comma nvrm_json.c 's/k++ != 0 ? "," : ""/i != 0 ? "," : ""/' core_test
mutant decorator-bound nvrm_family.c 's/if ((unsigned)d->caps\[i\].index >= NVRM_NCAPS)/if (0)/' core_test
mutant refresh-status nvrm.c 's/NVRM_E_IO : NVRM_OK/NVRM_OK : NVRM_OK/' core_test
mutant rm-least-privilege nvrm_rm.c 's/if (!allow_alloc)/if (0)/' cap_test
mutant opts-default nvrm.c 's/(opts->flags \& NVRM_ENUM_ALLOW_ALLOC) != 0);/1);/' cap_test
mutant opts-null nvrm.c 's/rc = ops->limit(ctx->be, opts != NULL \&\&$/rc = ops->limit(ctx->be, 1 ||/' cap_test
mutant struct-member include/nvrm/nvrm_info.h 's/nvrm_u64	vram_size, bar1_size/nvrm_u64	l2_size, vram_size, bar1_size/' core_test
mutant fake-str-swap nvrm_fake.c '/case NVRM_SP_VBIOS:/,/break;/s/g->p->vbios/g->p->gsp_firmware/' core_test
mutant fields-bound nvrm_fields.c 's/index < nvrm_nfields ?/1 ?/' core_test
mutant fields-abort nvrm_fields.c 's/abort();/return (NULL);/' core_test
mutant family-no-value nvrm_family.c 's/NVRM_R_FAMILY_NO_CLASS, NVRM_S_FAMILY/NVRM_R_FAMILY_UNKNOWN, NVRM_S_FAMILY/' core_test
mutant pci-unusable nvrm_rm_osinfo.c+nvrm_rm_prop.c+nvrm_rm.c 's/return (NVRM_R_VALUE_UNUSABLE);/return (NVRM_R_RM_FAILED);/' rm_test
mutant rm-pci-nocard nvrm_rm_prop.c 's/if (!g->have_card)/if (0)/' rm_test
mutant gpc-width nvrm_query.c 's/(mask >> NVRM_MAX_GPCS) != 0/0/' core_test
mutant enumerate-call-failure nvrm.c 's/if (info_has_call_failure(&ctx->dev\[i\].info))/if (0)/' core_test
mutant rm-version-errno nvrm_rm_open.c 's/rc != 0 \&\& errno != EINVAL/0/' rm_test
# memory and VA: each rule has a mutant that one of the memory tests kills
mutant owner-core nvrm_mem_obj.c '/^nvrm_mem_alloc/,/^}/s/	rc = nvrm_mem_owner_check(cl);/	rc = NVRM_OK;/' mem_test
mutant owner-skip-release nvrm_mem_obj.c '/^nvrm_mem_free/,/^}/s/nvrm_owner_is_me(\&cl->owner)/1/' mem_test
mutant owner-flag-gmap nvrm_mem_obj.c '/^nvrm_mem_gmap_drop/,/^}/s/nvrm_owner_is_me(\&cl->owner)/1/' mem_test
mutant owner-flag-cpu nvrm_mem_obj.c '/^nvrm_mem_cmap_drop/,/^}/s/nvrm_owner_is_me(\&cl->owner)/1/' rm_mem_test
mutant owner-flag-va nvrm_mem_va.c '/^nvrm_va_release/,/^}/s/r->b, nvrm_owner_is_me(\&cl->owner)/r->b, 1/' rm_mem_test
mutant owner-flag-close nvrm_mem_client.c '/^nvrm_client_close/,/^}/s/nvrm_owner_is_me(\&cl->owner)/1/' rm_mem_test
mutant rm-free-owner nvrm_rm_mem_client.c '/^nvrm_rmm_free_object/,/^}/s/if (!owner)/if (0)/' rm_mem_test
mutant rm-unmap-local nvrm_rm_mem_cpu.c '/^nvrm_rmm_unmap_cpu/,/^}/s/munmap(addr, m->bytes);/if (owner) munmap(addr, m->bytes);/' rm_mem_test
mutant va-merge nvrm_va.c 's/prev->end == addr/0/' mem_test
mutant attr-uncached nvrm_mem_attr.c 's/return (NVRM_ATTR_DEVICE);$/return (NVRM_ATTR_CACHED);/' mem_test
mutant attr-host-platform nvrm_mem_attr.c 's/return (host->vidmem_attr(wc));/return (NVRM_ATTR_WC);/' mem_test
mutant attr-arm64-device nvrm_platform_arm64.c 's/return (NVRM_ATTR_DEVICE);/return (NVRM_ATTR_WC);/' mem_test
mutant attr-arm64-reported nvrm_platform_arm64.c 's/if (!NVRM_HAVE(\*device_wc) || device_wc->value != 0)/if (0)/' mem_test
mutant attr-amd64-wc nvrm_platform_amd64.c 's/return (NVRM_ATTR_WC);/return (NVRM_ATTR_DEVICE);/' mem_test
mutant overlap nvrm_mem_gmap.c 's/if (overlaps(cl, p->va, len))/if (0)/' mem_test
mutant allow-map nvrm_mem_cmap.c 's/if (!cl->allow_map)/if (0)/' mem_test
mutant busy-reserve nvrm_mem_va.c 's/if (r->nmaps != 0)/if (0)/' mem_test
mutant release-retry nvrm_mem_obj.c 's/	if (rc != NVRM_OK \&\& keep)/	if (0)/' mem_test
mutant release-orphan nvrm_mem_obj.c 's/		g->mem = NULL;/		g->mem = g->mem;/' mem_test
mutant release-count nvrm_mem_client.c 's/cl->st.failed_releases++;/;/' mem_test
mutant default-page nvrm_mem_obj.c 's/return (BIG_PAGE);/return (MIN_PAGE);/' mem_test
mutant device-width nvrm_mem_cmap.c 's/while (w > len || ((uintptr_t)p \& (w - 1)) != 0)/while (w > len)/' mem_test
mutant size-zero nvrm_mem_priv.h 's/return (size == 0 || size == want);/return (size == want);/' mem_test
mutant fake-sparse nvrm_fake_mem_gpu.c 's/memset(p, 0, n);/(void)0;/' mem_test
mutant fake-exported nvrm_fake_mem_share.c 's/ || !o->exported//' mem_test
mutant fake-spare-limit nvrm_fake_mem_client.c 's/export_spare_limit(\*fd) :/NVRM_OK :/' mem_test
mutant fake-host-page nvrm_fake_mem_obj.c 's/		align = host;/		;/' mem_test
mutant fake-obj-leak nvrm_fake_mem_obj.c '/^nvrm_fake_mem_free/,/^}/s/		nvrm_fake_mem_obj_unref(m->o);//' mem_test
mutant rm-unmap-status nvrm_rm_mem_obj.c+nvrm_rm_mem_cpu.c 's/	return (p.status == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,$/	return (1 ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,/' rm_mem_test
mutant rm-page-writeback nvrm_rm_mem_obj.c 's/out->page_size = got;/out->page_size = a->page_size;/' rm_mem_test
mutant wb-default nvrm_rm_mem_obj.c 's/got = ps.bytes;/got = a->page_size;/' rm_mem_test
mutant rm-import-page nvrm_rm_mem_surface.c 's/ps->bytes = p.pageSize;/ps->bytes = 0;/' rm_mem_test
mutant rm-import-no-query nvrm_rm_mem_surface.c 's/if (st == NV_ERR_NOT_SUPPORTED)/if (0)/' rm_mem_test
mutant rm-import-page-known nvrm_rm_mem_surface.c 's/if (!nvrm_rmm_page_size_known(ps->bytes))/if (0)/' rm_mem_test
mutant chan-usermode-ctl nvrm_rm_chan_client.c 's/desc_open(c, NVRM_DESC_MAP, &c->usermode_fd/desc_open(c, NVRM_DESC_MAP_CTL, \&c->usermode_fd/' rm_mem_test
mutant chan-no-name nvrm_rm_chan_client.c 's/snprintf(err, errlen, "%s: %s", what, detail);/snprintf(err, errlen, "%s", detail);/' rm_mem_test
mutant chan-free-label nvrm_rm_chan_client.c 's/snprintf(what, sizeof(what), "free %s", name);/snprintf(what, sizeof(what), "unmap %s", name);/' rm_mem_test
mutant rm-huge-import nvrm_rm_mem_surface.c 's/		\*ps = 2097152;/		*ps = 536870912;/' rm_mem_test
mutant rm-coherency nvrm_rm_mem_surface.c 's/		return (NVRM_COH_WC);/		return (NVRM_COH_CACHED);/' rm_mem_test
mutant rm-va-end nvrm_rm_mem_client.c 's/va->end = vp.vaSize;/va->end = vp.vaBase + vp.vaSize;/' rm_mem_test
mutant rm-session-map nvrm_rm_mem_client.c 's/(allow_map ? 0 : SESSION_CPU_MAP)/0/' rm_mem_test
mutant rm-snoop nvrm_rm_mem_obj.c 's/_CACHE_SNOOP, _ENABLE) : 0);/_CACHE_SNOOP, _ENABLE) : DRF_DEF(OS46, _FLAGS, _CACHE_SNOOP, _ENABLE));/' rm_mem_test
mutant rm-close-sweep nvrm_rm_mem_va.c '/^nvrm_rmm_res_forget/,/^}/s/	free(r);//' rm_mem_test
mutant rm-alloc-unknown-page nvrm_rm_mem_obj.c 's/	if (ps.bytes == 0) {$/	if (0) {/' rm_mem_test
mutant rm-node nvrm_rm_mem_client.c 's/DEVICE_PATH_FMT, c->minor);/DEVICE_PATH_FMT, 0);/' rm_mem_test
mutant fake-orphan-mark nvrm_fake_mem_obj.c 's/			m->o->orphans++;/			(void)0;/' mem_test
mutant fake-map-user nvrm_fake_mem_obj.c 's/	return (g->wrapper == m->serial);/	return (g->o == m->o \&\& g->user == m->user);/' mem_test
mutant fake-leak-count nvrm_fake_mem_dev.c 's/	nvrm_fake_mem_st.leaked_objects += o->orphans < o->refs;/	(void)0;/' mem_test
mutant rm-give-back nvrm_rm_mem_obj.c '/^give_back/,/^}/s/	(void)nvrm_rm_free(c->s, c->device, m->h);//' rm_mem_test
mutant rm-writeback-text nvrm_rm_mem_obj.c 's/(uintmax_t)(a->page_size >> 10));/(uintmax_t)(a->page_size >> 11));/' rm_mem_test
mutant rm-leak nvrm_rm_gpu.c 's/		nvrm_rm_free(g->be, g->device, g->subdevice);//' rm_test
# merge-review fixes (Opus A R1 R6, Opus B 1-10): each has a mutant that must die
mutant ad10x-copy ad10x.c 's/\.cls_copy = AMPERE_DMA_COPY_B,/.cls_copy = 0,/' core_test
mutant ad10x-copy-wrong ad10x.c 's/\.cls_copy = AMPERE_DMA_COPY_B,/.cls_copy = 0xC6B5,/' core_test
mutant unknown-gpfifo nvrm_family.c 's/nvrm_core_unavail(&info->cls_gpfifo, reason, NVRM_S_FAMILY);/nvrm_core_unavail(\&info->cls_gpfifo, NVRM_R_INPUT_MISSING, NVRM_S_FAMILY);/' core_test
mutant unknown-compute nvrm_family.c 's/nvrm_core_unavail(&info->cls_compute, reason, NVRM_S_FAMILY);/nvrm_core_unavail(\&info->cls_compute, NVRM_R_INPUT_MISSING, NVRM_S_FAMILY);/' core_test
mutant unknown-eng3d nvrm_family.c 's/nvrm_core_unavail(&info->cls_eng3d, reason, NVRM_S_FAMILY);/nvrm_core_unavail(\&info->cls_eng3d, NVRM_R_INPUT_MISSING, NVRM_S_FAMILY);/' core_test
mutant unknown-copy nvrm_family.c 's/nvrm_core_unavail(&info->cls_copy, reason, NVRM_S_FAMILY);/nvrm_core_unavail(\&info->cls_copy, NVRM_R_INPUT_MISSING, NVRM_S_FAMILY);/' core_test
mutant unknown-family-reason nvrm_query.c+nvrm_family.c 's/reason = NVRM_R_FAMILY_UNKNOWN;/reason = NVRM_R_INPUT_MISSING;/' core_test
mutant unknown-family-name nvrm_family.c 's/info->family.reason = reason;/info->family.reason = NVRM_R_INPUT_MISSING;/' core_test
mutant cap-name-1 nvrm_names.c 's/^	"ats",/	"ats_x",/' core_test
mutant cap-name-6 nvrm_names.c 's/^	"os_device_wc_active",/	"os_wc",/' core_test
mutant cap-dup-0 nvrm_names.c 's/^	"dmabuf_export",/	"ats",/' core_test
mutant member-after-caps include/nvrm/nvrm_info.h 's/^	unsigned	ndecorators;/	nvrm_u64	l2_size;\
	unsigned	ndecorators;/' core_test
mutant member-after-decorators include/nvrm/nvrm_info.h 's/^	const char	\*decorators\[NVRM_MAX_DECORATORS\];/&\
	nvrm_u64	l2_size;/' core_test
mutant source-rm-gpu-id nvrm_query.c 's/\[NVRM_P_RM_GPU_ID\] = NVRM_S_RM,/[NVRM_P_RM_GPU_ID] = NVRM_S_OS,/' core_test
mutant source-subsystem nvrm_query.c 's/\[NVRM_P_PCI_SUBSYSTEM_VENDOR\] = NVRM_S_RM,/[NVRM_P_PCI_SUBSYSTEM_VENDOR] = NVRM_S_OS,/' core_test
mutant source-cap-os nvrm_query.c 's/\[NVRM_P_CAP_OS_DEVICE_WC\] = NVRM_S_OS,/[NVRM_P_CAP_OS_DEVICE_WC] = NVRM_S_RM,/' core_test
mutant source-derived nvrm_query.c 's/info->implementation.value, NVRM_S_DERIVED);/info->implementation.value, NVRM_S_RM);/' core_test
mutant registry-once nvrm_registry.c '/^nvrm_backend_select/,/^}/s/pthread_once(&builtins_once, register_builtins);/if (nregistered == 0) register_builtins();/' core_test
mutant fork-guard nvrm_owner.c 's/return (my_pid() == o->pid \&\& fork_generation == o->generation);/return (1);/' rm_test
mutant fork-generation nvrm_owner.c 's/fork_generation++;/;/' rm_test
mutant fork-pid-only nvrm_owner.c 's/ \&\& fork_generation == o->generation//' rm_test
mutant fork-generation-open nvrm_owner.c 's/o->generation = fork_generation;/o->generation = fork_generation + 1;/' rm_test
mutant fd-leak-version nvrm_rm_open.c '/NVRM_RM_VERSION, NVRM_RM_VERSION);/,/NVRM_E_VERSION/s/SYS->close(be->fd);//' rm_test
mutant fork-guard-gpu nvrm_rm_gpu.c 's/	if (nvrm_rm_owner(g->be)) {/	if (1) {/' rm_test
mutant fork-guard-pid nvrm_owner.c 's/o->pid = my_pid();/o->pid = 0;/' rm_test
mutant nogpu-error nvrm.c 's|/\* No GPU is a result, not an error: the context holds zero devices. \*/|if (rc == NVRM_OK \&\& n == 0) rc = NVRM_E_NODEV;|' core_test
# channels: every rule has a focused mutant
mutant chan-capacity nvrm_chan_submit.c 's/for (run = 0; run < ch->entries - 1; run++) {/for (run = 0; run < ch->entries; run++) {/' chan_test
mutant chan-slot-gating nvrm_chan_submit.c 's/if (ch->slot_point\[slot\] > ch->completed) {/if (0) {/' chan_test
mutant chan-incomplete-split nvrm_chan_submit.c 's/unit = unit_len(e, n, pos + len);/unit = 1;/' chan_test
mutant chan-ticket-order nvrm_chan_submit.c 's/if (ch->q_head != \&sc->w) {/if (0) {/' chan_test
mutant chan-queued-deadline nvrm_chan_state.c '/^nvrm_chan_wait_turn/,/^}/s/if (nvrm_chan_deadline_reached(deadline))/if (0)/' chan_test
mutant chan-turn-broadcast nvrm_chan_state.c 's/(void)pthread_cond_broadcast(\&ch->turn);//' chan_test
mutant chan-flush-order nvrm_chan_submit.c 's/nvrm_barrier_normal();/ch->cl->ops->chan->gp_put(ch->b, put);/' chan_test
mutant chan-release-wfi nvrm_methods.h 's/NVRM_SEM_RELEASE | NVRM_SEM_WFI | NVRM_SEM_PAYLOAD_64/NVRM_SEM_RELEASE | NVRM_SEM_PAYLOAD_64/' chan_test
mutant chan-payload-64 nvrm_methods.h 's/NVRM_SEM_RELEASE | NVRM_SEM_WFI | NVRM_SEM_PAYLOAD_64/NVRM_SEM_RELEASE | NVRM_SEM_WFI/' chan_test
mutant chan-dead-only-own nvrm_fake_chan.c 's/if (b->error == 0) {/for (b = nvrm_fake_chan_list; b != NULL; b = b->next) if (b->error == 0) {/' chan_test
mutant chan-acq-geq nvrm_fake_chan_methods.c 's/(int64_t)(value - payload) < 0/(int64_t)(value - payload) <= 0/' chan_test
mutant chan-copy-on-graphics nvrm_chan_create.c 's/if (ch->runlist == NVRM_RUNLIST_GRAPHICS \&\&/if (0 \&\&/' chan_test
# review round 1: the wire encoding, the kick before a space wait, fork children,
# the semaphore sanity check, a refused destroy, wakeups, deadlines and grants
mutant chan-addr-lo-encoding nvrm_methods.h 's/seg\[1\] = (uint32_t)sem_va \& 0xfffffffcU;/seg[1] = (uint32_t)((sem_va >> 2) \& 0x3fffffffU);/' chan_test
mutant chan-no-kick-before-wait nvrm_chan_submit.c '/^submit_step/,/^}/s/if (ch->kick_pending) {/if (0) {/' chan_test
mutant chan-fork-refresh nvrm_chan_state.c '/^nvrm_chan_refresh_all/,/^}/s/if (!nvrm_owner_is_me(\&ch->cl->owner))/if (0)/' chan_test
mutant chan-no-sem-check nvrm_chan_state.c '/^sem_update/,/^}/s/if (value > ch->submitted || value < ch->completed)/if (0)/' chan_test
mutant chan-free-on-destroy-failure nvrm_chan.c '/^nvrm_chan_destroy/,/^}/s/if (!held)/if (1)/' chan_test
mutant chan-lost-wakeup nvrm_fake_chan.c 's/if (nvrm_fake_chan_progress_count == gen)/if (1)/' chan_test
mutant chan-sleep-past-deadline nvrm_chan_state.c 's/return (left < nvrm_chan_slice_ns ? left : nvrm_chan_slice_ns);/return (nvrm_chan_slice_ns);/' chan_test
mutant chan-set-object-any nvrm_fake_chan_methods.c 's/if (data != 0 \&\& data != b->granted\[subch\]) {/if (0) {/' chan_test
mutant chan-ring-writable nvrm_chan_create.c 's/	    .flags = NVRM_MAP_READ_ONLY };/	    .flags = 0 };/' chan_test
mutant chan-stats-v11 nvrm_mem_client.c 's/if (want != sizeof(full) \&\& want != v11)/if (want != sizeof(full))/' mem_test
# the channel mutants pin: the ring space rule, the ordered submit queue, the
# release segment reuse, a refused destroy kept until close and forgotten at
# close, the fork child that makes no backend call, the fake engine running
# one process's channels only, a backend without forget refused, and the
# client stats size rule
mutant chan-segment-reuse nvrm_chan_submit.c 's/if (ch->slot_point\[slot\] > ch->completed)/if (0)/' chan_test
mutant chan-held-forget nvrm_chan.c '/^release_held_owner/,/nvrm_chan_create_unwind(ch);/s/forget_record(cl, ch);//' chan_test
mutant chan-foreign-run nvrm_fake_chan_run.c 's/if (!nvrm_owner_is_me(\&b->core->cl->owner))/if (0)/' chan_test
mutant chan-forget-required nvrm_chan_create.c 's/^	if (!chan_ops_ready(cl->ops->chan))$/	if (0)/' chan_test
mutant chan-stats-zero-size nvrm_mem_client.c 's/size_t want = st->size == 0 ? sizeof(full) : st->size;/size_t want = st->size == 0 ? v11 : st->size;/' mem_test
mutant chan-quiesce-skip nvrm_chan.c 's/cl->ops->chan->quiesce(ch->b, cl->errmsg, sizeof(cl->errmsg));/NVRM_OK;/' chan_test
mutant chan-quiesce-fail-free nvrm_chan.c '/^release_held_owner/,/^}/s/^	if (rc == NVRM_OK) {$/	if (1) {/' chan_test
mutant chan-child-forget nvrm_chan.c '/^release_held_child/,/^}/s/forget_record(cl, ch);//' chan_test
mutant chan-live-held nvrm_chan.c 's/^	if (held == 0)$/	if (1)/' chan_test
# the semaphores and the OS event: every rule has a focused mutant
mutant sem-compare nvrm_sem_wait.c 's/return ((int64_t)(current - wanted) >= 0);/return (current >= wanted);/' sem_test
mutant sem-lost nvrm_sem_wait.c 's/if (st.state != NVRM_CHAN_ALIVE)/if (0)/' sem_test
mutant sem-deadline nvrm_sem_wait.c 's/if (nvrm_deadline_reached(deadline))/if (1)/' sem_test
mutant sem-sysmem nvrm_sem_pool.c 's/\.kind = NVRM_MEM_SYSMEM, \.bytes = mapbytes/.kind = NVRM_MEM_VRAM, .bytes = mapbytes/' sem_test
mutant sem-slot-of-pool nvrm_sem_slot.c 's/if (!slot_in_table(pool, slot))/if (slot == NULL)/' sem_test
mutant sem-slot-table-end nvrm_sem_slot.c 's/at >= first + (uintptr_t)pool->nslots \* sizeof(\*pool->tab))/0)/' sem_test
mutant sem-slot-table-align nvrm_sem_slot.c 's/return ((at - first) % sizeof(\*pool->tab) == 0);/return (1);/' sem_test
mutant sem-slot-given-back nvrm_sem_slot.c 's/if (!slot->used)/if (0)/' sem_test
mutant sem-import-mem-bound nvrm_sem_slot.c 's/if (ext->pool_bytes > held)/if (0)/' sem_test
mutant sem-import-cap nvrm_sem_slot.c 's/if (ext->pool_bytes > (uint64_t)NVRM_SEM_SLOTS_MAX \*/if (0 \&\& ext->pool_bytes > (uint64_t)NVRM_SEM_SLOTS_MAX */' sem_test
mutant event-open-null nvrm_event.c 's/if (evp == NULL)/if (0)/' sem_test
mutant event-alive nvrm_event.c 's/return (ev != NULL \&\& nvrm_live_has(\&live_events, ev));/return (1);/' sem_test
mutant event-dead-poll nvrm_event.c '/^nvrm_event_poll/,/^}/s/if (!event_alive(ev))/if (0)/' sem_test
mutant rm-res-forget-unlist nvrm_rm_mem_va.c '/^nvrm_rmm_res_forget/,/^}/s/nvrm_rmm_res_unlink(r);//' rm_mem_test
mutant chan-defer-mem-walk nvrm_chan.c '/^defer_release/,/^}/s/\*pp != NULL \&\& \*pp != m/*pp != m/' chan_test
mutant chan-defer-res-walk nvrm_chan.c '/^defer_release/,/^}/s/\*rp != NULL \&\& (\*rp)->va != ch->ring_va/(*rp)->va != ch->ring_va/' chan_test
mutant sem-slot-va nvrm_sem_slot.c 's/\*va = pool->va + (uint64_t)slot->index \* NVRM_SEM_SLOT_BYTES;/*va = pool->va;/' sem_test
mutant sem-ext-magic nvrm_sem_slot.c 's/ext->magic != NVRM_SEM_EXT_MAGIC ||/0 ||/' sem_test
mutant sem-ext-slot nvrm_sem_slot.c 's/if (ext->slot >= slots)/if (0)/' sem_test
mutant sem-export-fd nvrm_sem_slot.c 's/rc = nvrm_mem_export_fd(pool->mem, fd);/rc = NVRM_OK;/' sem_test
mutant sem-imported-va nvrm_sem_slot.c 's/if (pool->imported)/if (0)/' sem_test
mutant sem-no-event nvrm_sem_slot.c+nvrm_sem_wait.c 's/if (pool->event == NULL)/if (0)/' sem_test
mutant event-pollnval nvrm_event.c 's/errno = EBADF;/errno = 0;/' sem_test
mutant event-poll-read nvrm_event.c 's/return ((pfd.revents \& (POLLIN | POLLHUP | POLLERR)) != 0 ? 1 : 0);/return (1);/' sem_test
mutant event-open-noevent nvrm_event.c 's/if (ops == NULL)/if (0)/' sem_test
# the timeout is an error, the pool gives back what it holds, the fork child
# makes no device call, a handle that is not alive is refused, an event is
# closed once, and the wait goes on with poll(2) when the kqueue is refused
mutant sem-timeout-ok nvrm_sem_wait.c 's/return (nvrm_client_fail(pool->cl, NVRM_E_TIMEOUT, "timed out after "/return (nvrm_client_fail(pool->cl, NVRM_OK, "timed out after "/' sem_test
mutant sem-timeout-message nvrm_sem_wait.c 's/waiting for point %ju of slot %u (the first of %u): the "/waiting for a semaphore (%ju %u %u): the "/' sem_test
mutant sem-forget-free nvrm_sem_pool.c 's/^		nvrm_mem_free(pool->mem);$/		;/' sem_test
mutant sem-forget-va nvrm_sem_pool.c 's/(void)nvrm_va_release(pool->cl, pool->va);/;/' sem_test
mutant sem-forget-event nvrm_sem_pool.c 's/(void)nvrm_event_close(pool->event);/;/' sem_test
mutant sem-stale-pool nvrm_sem_pool.c+nvrm_sem_slot.c+nvrm_sem_wait.c 's/if (!nvrm_live_has(&nvrm_sem_live_pools, pool))/if (0)/' sem_test
mutant sem-stale-client nvrm_sem_pool.c+nvrm_sem_slot.c 's/if (!nvrm_client_is_live(cl))/if (0)/' sem_test
mutant sem-null-out nvrm_sem_slot.c 's/if (value == NULL)/if (0)/' sem_test
mutant sem-fork-device nvrm_chan.c '/^nvrm_chan_release_held/,/^}/s/if (nvrm_owner_is_me(&cl->owner))/if (1)/' sem_test
mutant sem-fork-mem-owner nvrm_mem_obj.c '/^nvrm_mem_free(/,/^}/s/nvrm_owner_is_me(&cl->owner)/1/' sem_test
mutant event-double-close nvrm_event.c 's/if (!nvrm_live_del(&live_events, ev))/if (0)/' sem_test
mutant event-no-demote nvrm_event.c 's/ev_demote(ev, "the kevent wait was refused", errno);/;/' sem_test
mutant event-register-ignored nvrm_event.c 's/if (ev_kevent(ev->kq, \&kev, 1, NULL, 0, NULL) < 0)/if (0)/' sem_test
mutant event-error-flag nvrm_event.c 's/if ((out.flags \& EV_ERROR) != 0) {/if (0) {/' sem_test
mutant event-wait-kind nvrm_event.c 's/return (ev->kq >= 0 ? NVRM_EVENT_WAIT_KEVENT : NVRM_EVENT_WAIT_POLL);/return (NVRM_EVENT_WAIT_KEVENT);/' sem_test
mutant lib-caps-events nvrm_family.c 's/ops->event != NULL,/1,/' core_test
mutant lib-caps-semaphores nvrm_family.c 's/ops->chan != NULL,/1,/' core_test
mutant fake-event-raise nvrm_fake_sem.c 's/if (b->bc != bc)/if (0)/' sem_test
mutant fake-event-drain nvrm_fake_sem.c 's/total += (int)n;/(void)n;/' sem_test

