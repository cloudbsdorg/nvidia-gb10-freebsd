#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# prime_import_test.sh, part 2 of 4: patched sources
# Sourced by prime_import_test.sh; not a program of its own.
#

check_tree() {
	_t=$1
	# R1
	_ex=$(awk '/rmclientGetCachedPrivilege\(pClient\) >= RS_PRIV_LEVEL_KERNEL/ { on = 1 }
	           on { print; if (++n >= 8) exit }' "$_t/ogkm/$OSMEM")
	case $_ex in
	*NVOS32_DESCRIPTOR_TYPE_OS_PAGE_ARRAY*) ;;
	*) echo "R1: a kernel RM client may not create a page-array descriptor"; return ;;
	esac
	# K1
	body "$_t/ogkm/$KAPIC" GetSystemMemoryHandleFromPageArray "$TMPD/k.c" || {
		echo "K1: no GetSystemMemoryHandleFromPageArray in the KAPI"; return; }
	grep -q 'NVOS32_DESCRIPTOR_TYPE_OS_PAGE_ARRAY' "$TMPD/k.c" || { echo "K1: not a page-array descriptor"; return; }
	grep -q '_WRITE_BACK' "$TMPD/k.c" || { echo "K1: write-back caching is not requested"; return; }
	grep -q '_WRITE_COMBINE\|_UNCACHED' "$TMPD/k.c" && { echo "K1: asks for a cache mode the page-array path refuses"; return; }
	grep -q '_CONTIGUOUS' "$TMPD/k.c" && { echo "K1: asks for a contiguous allocation"; return; }
	grep -Eq 'pages[[:space:]]*==[[:space:]]*NvP64_NULL' "$TMPD/k.c" || { echo "K1: a NULL array is not refused"; return; }
	before "$TMPD/k.c" 'nvRmApiAlloc(' 'descriptor[[:space:]]*==[[:space:]]*NvP64_NULL' || {
		echo "K1: the caller is not told whether the RM took the array"; return; }
	grep -q 'pPagesTaken' "$TMPD/k.c" || { echo "K1: no out parameter for the ownership"; return; }
	# D1
	body "$_t/$DMABUF" nv_drm_gem_prime_import_sg_table "$TMPD/imp.c" || { echo "D1: no import function"; return; }
	before "$TMPD/imp.c" 'getSystemMemoryHandleFromDmaBuf(' '__nv_drm_gem_dma_buf_import_pages(' || {
		echo "D1: the page-array import does not follow the RM's own import"; return; }
	body "$_t/$DMABUF" __nv_drm_gem_dma_buf_import_pages "$TMPD/ip.c" || { echo "D1: no __nv_drm_gem_dma_buf_import_pages"; return; }
	before "$TMPD/ip.c" 'getSystemMemoryHandleFromPageArray[[:space:]]*==[[:space:]]*NULL' 'nv_import_pages(' || {
		echo "D1: an nvidia-modeset.ko without the page-array entry is not refused before the pages are wired"; return; }
	grep -Eq 'extern[^;]*nv_(un)?import_pages' "$_t/$DMABUF" && { echo "D1: nvidia-drm declares nv_import_pages itself instead of using the shared header"; return; }
	before "$TMPD/ip.c" 'nvpi_fill(' 'nv_import_pages(' || { echo "D1: the pages are wired before the scatter list is checked"; return; }
	before "$TMPD/ip.c" 'nv_import_pages(' 'getSystemMemoryHandleFromPageArray(' || { echo "D1: the KAPI is called before the pages are wired"; return; }
	grep -q 'NVPI_DESC_MAGIC' "$TMPD/ip.c" || { echo "D1: the descriptor for the export is not set up"; return; }
	grep -q 'nvpi_str(' "$TMPD/ip.c" || { echo "D1: a refusal does not say why"; return; }
	grep -q 'NV_DRM_DEV_LOG_ERR' "$TMPD/ip.c" || { echo "D1: a refusal is not logged"; return; }
	before "$TMPD/ip.c" 'getSystemMemoryHandleFromPageArray(' 'nv_unimport_pages(' || {
		echo "D1: the array is not given back when the RM did not take it"; return; }
	grep -Eq '!pages_taken|pages_taken[[:space:]]*==[[:space:]]*(NV_FALSE|0)' "$TMPD/ip.c" || {
		echo "D1: the array is given back without asking whether the RM took it"; return; }
	body "$_t/$DMABUF" __nv_drm_pi_page_at "$TMPD/dp.c" || { echo "D1: no __nv_drm_pi_page_at"; return; }
	grep -q 'vm_phys_paddr_to_vm_page(' "$TMPD/dp.c" && grep -q 'PG_FICTITIOUS' "$TMPD/dp.c" || {
		echo "D1: nvidia-drm does not check that a page is managed RAM"; return; }
	tr '\n' ' ' < "$TMPD/ip.c" > "$TMPD/ipflat.c"
	grep -Eq 'getSystemMemoryHandleFromPageArray\([^;]*[[:space:],]size[[:space:]]*-[[:space:]]*1[[:space:]]*,' "$TMPD/ipflat.c" || {
		echo "D4: the KAPI limit is not size - 1 (the RM would read one page past the array)"; return; }
	grep -q 'nvpi_life_take(' "$TMPD/ip.c" || { echo "D4: the exporter's dma-buf is not held when the pages are imported"; return; }
	grep -q 'nvpi_page_claimable(' "$TMPD/dp.c" || { echo "D5: nvidia-drm does not use the shared page check"; return; }
	# D2
	body "$_t/$DMABUF" __nv_drm_gem_dma_buf_free "$TMPD/fr.c" || { echo "D2: no free function"; return; }
	before "$TMPD/fr.c" 'nvKms->freeMemory(' 'drm_prime_gem_destroy(' || { echo "D2: the GEM object is destroyed before the RM handle is freed"; return; }
	before "$TMPD/fr.c" 'drm_prime_gem_destroy(' 'nv_drm_free(nv_dma_buf->pages)' || { echo "D2: the retained page array is not freed after the GEM object"; return; }
	before "$TMPD/fr.c" 'nv_drm_free(nv_dma_buf->pages)' 'nvpi_life_drop(' || { echo "D4: the exporter's dma-buf is dropped before the pages are released"; return; }
	before "$TMPD/fr.c" 'nvKms->freeMemory(' 'nvpi_life_drop(' || { echo "D4: the exporter's dma-buf is dropped before the RM handle is freed"; return; }
	before "$TMPD/fr.c" 'nvpi_life_drop(' 'nv_drm_free(nv_dma_buf);' || { echo "D4: the exporter's dma-buf is not dropped as the last step"; return; }
	# D3
	body "$_t/$DMABUF" nv_drm_gem_export_dmabuf_memory_ioctl "$TMPD/ex.c" || { echo "D3: no export ioctl"; return; }
	grep -Fq '&nv_dma_buf->pi_desc' "$TMPD/ex.c" || { echo "D3: the export is not served from the retained descriptor"; return; }
	grep -Fq 'nv_dma_buf->sgt' "$TMPD/ex.c" && { echo "D3: the export hands the OS layer a Linux sg_table"; return; }
	before "$TMPD/ex.c" 'nv_dma_buf->pages[[:space:]]*==[[:space:]]*NULL' 'getSystemMemoryHandleFromSgt(' || {
		echo "D3: a buffer without a retained descriptor is not refused"; return; }
	tr '\n' ' ' < "$TMPD/ex.c" > "$TMPD/exflat.c"
	grep -Eq 'if \(!nv_dma_buf->base\.pMemory[[:space:]]*\|\|[[:space:]]*nv_dma_buf->pages[[:space:]]*!=[[:space:]]*NULL\)' "$TMPD/exflat.c" || {
		echo "D3: a buffer whose pages were imported is exported straight from the page-array handle, which holds no reference on the exporter"; return; }
	grep -Eq 'exportMemory\([^;]*pTmpMemory[[:space:]]*\?[[:space:]]*pTmpMemory[[:space:]]*:[[:space:]]*nv_dma_buf->base\.pMemory' "$TMPD/exflat.c" || {
		echo "D3: the export prefers the page-array handle over the SGT one"; return; }
	# O1
	body "$_t/$OSF" nv_import_pages "$TMPD/ni.c" || { echo "O1: no nv_import_pages in $OSF"; return; }
	grep -q 'nvpi_array_ok(' "$TMPD/ni.c" || { echo "O1: nv_import_pages does not check the page count with nvpi_array_ok"; return; }
	before "$TMPD/ni.c" 'os_alloc_mem(' 'nvpi_wire(' || { echo "O1: the array is not allocated with os_alloc_mem before the wiring"; return; }
	before "$TMPD/ni.c" 'nvpi_wire(' 'os_free_mem(' || { echo "O1: a failed wiring does not free the array"; return; }
	grep -q 'nv_pi_status(' "$TMPD/ni.c" || { echo "O1: the wiring result is not mapped by the one status function"; return; }
	body "$_t/$OSF" nv_pi_status "$TMPD/st.c" && grep -q 'NVPI_PAGE_BUSY' "$TMPD/st.c" && grep -q 'NV_ERR_BUSY_RETRY' "$TMPD/st.c" || { echo "O1: a page the exporter holds busy is not reported as a retry"; return; }
	grep -q 'NVPI_PAGE_CHANGED' "$TMPD/st.c" && ! grep -A1 'NVPI_PAGE_CHANGED' "$TMPD/st.c" | grep -q 'BUSY_RETRY' || { echo "O1: a page that changed for good is reported as a retry"; return; }
	body "$_t/$OSF" nv_unimport_pages "$TMPD/nu.c" || { echo "O1: no nv_unimport_pages"; return; }
	before "$TMPD/nu.c" 'nvpi_unwire(' 'os_free_mem(' || { echo "O1: nv_unimport_pages does not unwire and free"; return; }
	# O2: the wire path, in the bodies of its own operations
	grep -Eq 'vm_page_unwire\(.*,[[:space:]]*PQ_ACTIVE\)' "$_t/$OSF" || { echo "O2: the unwire is not vm_page_unwire(..., PQ_ACTIVE)"; return; }
	grep -Eq 'vm_page_unwire\(.*,[[:space:]]*PQ_ACTIVE\)' "$_t/$OSC" || { echo "O2: the RM's own unwire changed; revisit the parity"; return; }
	body "$_t/$OSF" nv_pi_wire "$TMPD/w.c" && grep -q 'vm_page_wire(' "$TMPD/w.c" || { echo "O2: the wire is not vm_page_wire()"; return; }
	body "$_t/$OSF" nv_busy_try "$TMPD/tb.c" && grep -q 'vm_page_tryxbusy(' "$TMPD/tb.c" || { echo "O2: the busy operation does not busy the page (nv_busy_try)"; return; }
	body "$_t/$OSF" nv_busy_release "$TMPD/ub.c" && grep -q 'vm_page_xunbusy(' "$TMPD/ub.c" || { echo "O2: the busy operation does not unbusy the page (nv_busy_release)"; return; }
	grep -Eq '\.try_busy[[:space:]]*=[[:space:]]*nv_busy_try' "$_t/$OSF" && grep -Eq '\.unbusy[[:space:]]*=[[:space:]]*nv_busy_release' "$_t/$OSF" || { echo "O2: the wire or dirty operations do not use the busy operations"; return; }
	grep -c '\.try_busy[[:space:]]*=[[:space:]]*nv_busy_try' "$_t/$OSF" | grep -q '^2$' || { echo "O2: the wiring and the dirty step do not both busy through nv_busy_try"; return; }
	body "$_t/$OSF" nv_pi_claimable "$TMPD/pa.c" || { echo "O2: no nv_pi_claimable"; return; }
	grep -q 'nvpi_page_claimable(' "$TMPD/pa.c" && grep -q 'PG_FICTITIOUS' "$TMPD/pa.c" && grep -q 'object[[:space:]]*!=[[:space:]]*NULL' "$TMPD/pa.c" || {
		echo "O2: the OS layer's re-check of a page is not the shared check with the fictitious and object tests"; return; }
	grep -q 'object[[:space:]]*!=[[:space:]]*NULL\|nvpi_page_claimable' "$TMPD/dp.c" || {
		echo "O2: a page that belongs to a VM object is not refused in nvidia-drm"; return; }
	# the dirty step: in our file, decided by the core, every operation real
	body "$_t/$OSC" os_unlock_user_pages "$TMPD/ou.c" || { echo "O2: no os_unlock_user_pages"; return; }
	grep -q 'nvpi_os_dirty(' "$TMPD/ou.c" || { echo "O2: os_unlock_user_pages does not use the guarded dirty step (vm_page_dirty panics on a page that is not valid)"; return; }
	grep -q 'vm_page_dirty(' "$TMPD/ou.c" && { echo "O2: os_unlock_user_pages still calls vm_page_dirty() itself"; return; }
	body "$_t/$OSF" nv_dirty_delay "$TMPD/d2.c" && grep -q 'DELAY(NVPI_DIRTY_SPIN_US)' "$TMPD/d2.c" || { echo "O2: the dirty step does not spin for a busy page with DELAY(NVPI_DIRTY_SPIN_US)"; return; }
	grep -q 'vm_page_busy_acquire(\|pause(\|THREAD_CAN_SLEEP\|msleep(' "$TMPD/d2.c" && { echo "O2: the dirty step sleeps in the RM's teardown, which may hold locks the sleep check does not see"; return; }
	grep -Eq '\.delay[[:space:]]*=[[:space:]]*nv_dirty_delay' "$_t/$OSF" || { echo "O2: the dirty operations do not use nv_dirty_delay"; return; }
	grep -Eq '^[[:space:]]+int[[:space:]]+dirty_spin[[:space:]]*=[[:space:]]*NVPI_DIRTY_SPIN_BUDGET;' "$TMPD/ou.c" && grep -q 'nvpi_os_dirty(user_pages\[i\],[[:space:]]*&dirty_spin)' "$TMPD/ou.c" || { echo "O2: the spin budget is not one per os_unlock_user_pages call, shared by all its pages"; return; }
	body "$_t/$OSF" nv_dirty_all_valid "$TMPD/d4.c" && grep -q 'vm_page_all_valid(' "$TMPD/d4.c" || { echo "O2: the validity is not asked with vm_page_all_valid"; return; }
	body "$_t/$OSF" nv_dirty_dirty "$TMPD/d5.c" && grep -q 'vm_page_dirty(' "$TMPD/d5.c" || { echo "O2: the dirty step does not dirty"; return; }
	body "$_t/$OSF" nvpi_os_dirty "$TMPD/od.c" || { echo "O2: no nvpi_os_dirty"; return; }
	grep -q 'nvpi_dirty_page(' "$TMPD/od.c" || { echo "O2: the dirty decision is not the core's (nvpi_dirty_page)"; return; }
	grep -q 'atomic_add_long(&nvpi_dirty_refused' "$TMPD/od.c" && grep -q 'atomic_add_long(&nvpi_dirty_busy_fallback' "$TMPD/od.c" || { echo "O2: a refusal or a busy fallback is not counted"; return; }
	grep -q 'SYSCTL_ULONG(_hw, OID_AUTO, nvidia_unlock_dirty_refused, CTLFLAG_RD' "$_t/$OSF" && grep -q 'SYSCTL_ULONG(_hw, OID_AUTO, nvidia_unlock_dirty_busy_fallback, CTLFLAG_RD' "$_t/$OSF" || { echo "O2: the counters are not read-only sysctls"; return; }
	grep -Eq 'printf\([^;]*%p' "$TMPD/od.c" && { echo "O2: the tripwire prints a kernel pointer"; return; }
	grep -q 'VM_PAGE_TO_PHYS' "$TMPD/od.c" && { echo "O2: the tripwire log line prints a physical address to an unprivileged reader of dmesg"; return; }
	grep -q 'PRIME-IMPORT.md' "$TMPD/od.c" && grep -q 'Track #2228' "$TMPD/od.c" || { echo "O2: the tripwire log line does not say where to report it and what to read"; return; }
	grep -q 'imported = 1' "$TMPD/ip.c" || { echo "D1: the descriptor is not marked imported once the RM has the pages (the second-wiring rule needs it)"; return; }
	grep -q 'ppsratecheck(' "$TMPD/od.c" || { echo "O2: the tripwire log is not rate limited"; return; }
	# NVIDIA's proprietary files carry no logic of ours, only calls into our file
	# only the lines our patch adds count: the file itself is full of NVIDIA's vm_page_ calls
	diff "$PRISTINE/$SUBR" "$_t/$SUBR" | grep '^>' | grep -v 'nvpi_os_' | grep -Eq 'vm_page_|nv_pi_|nvpi_(import|release|register|unregister|wire|unwire)\(' && { echo "SRC: logic of ours sits in NVIDIA's proprietary nvidia_subr.c"; return; }
	head -20 "$repo/driver/core/pageimport/nv_pageimport_os.c" | grep -q 'SPDX-License-Identifier: BSD-3-Clause' || { echo "SRC: the OS file lacks its BSD SPDX line"; return; }
	# O3
	body "$_t/$SUBR" nv_register_sgt "$TMPD/rs.c" || { echo "O3: no nv_register_sgt"; return; }
	grep -q 'nvpi_os_register(' "$TMPD/rs.c" || { echo "O3: nv_register_sgt does not register (a stub that lies)"; return; }
	grep -q 'NV_ERR_' "$TMPD/rs.c" && { echo "SRC: nv_register_sgt decides refusals itself instead of calling nvpi_os_register"; return; }
	body "$_t/$OSF" nvpi_os_register "$TMPD/rg.c" || { echo "O3: no nvpi_os_register"; return; }
	grep -q 'nvpi_register(' "$TMPD/rg.c" && grep -Eq '\*priv_data[[:space:]]*=[[:space:]]*import_sgt' "$TMPD/rg.c" || { echo "O3: the registration does not go through the core or sets no private data (the RM asserts on it)"; return; }
	grep -q 'nv_pi_status(' "$TMPD/rg.c" || { echo "O3: the registration result is not mapped by the one status function"; return; }
	grep -q 'printf(' "$TMPD/rg.c" "$TMPD/ni.c" && { echo "O3: an unprivileged caller can drive an unlimited log line from the wiring"; return; }
	body "$_t/$OSF" nv_pi_rewire_ok "$TMPD/rw.c" && grep -q 'PG_FICTITIOUS' "$TMPD/rw.c" && grep -q 'vm_page_wired(' "$TMPD/rw.c" || { echo "O3: the second wiring of an imported buffer does not accept a wired page with an object (the exporter's mapping faults pages in)"; return; }
	grep -q 'is_peer_mmio' "$TMPD/rg.c" || { echo "O3: the peer MMIO refusal is gone"; return; }
	body "$_t/$SUBR" nv_unregister_sgt "$TMPD/us.c" || { echo "O3: no nv_unregister_sgt"; return; }
	grep -q 'nvpi_os_unregister(' "$TMPD/us.c" || { echo "O3: nv_unregister_sgt does not call nvpi_os_unregister"; return; }
	body "$_t/$OSF" nvpi_os_unregister "$TMPD/ug.c" || { echo "O3: no nvpi_os_unregister"; return; }
	grep -q 'nvpi_unregister(' "$TMPD/ug.c" && grep -Eq '\*import_sgt[[:space:]]*=' "$TMPD/ug.c" && grep -Eq '\*import_priv[[:space:]]*=' "$TMPD/ug.c" || { echo "O3: nvpi_os_unregister does not unwire and hand back the descriptor and the owner"; return; }
	body "$_t/$SUBR" nv_dma_import_sgt "$TMPD/is.c" || { echo "O3: no nv_dma_import_sgt"; return; }
	grep -q 'nvpi_os_import(' "$TMPD/is.c" || { echo "O3: nv_dma_import_sgt does not take the owner"; return; }
	body "$_t/$OSF" nvpi_os_import "$TMPD/oi.c" && grep -q 'NVPI_CLOSING' "$TMPD/oi.c" && grep -q 'ppsratecheck(&nvpi_closing_lasttime' "$TMPD/oi.c" && grep -q 'printf(' "$TMPD/oi.c" || { echo "O3: a refused export (closed gate) is not logged, rate limited on its own"; return; }
	grep -q 'nvpi_import(' "$TMPD/oi.c" || { echo "O3: nvpi_os_import does not take the owner through the core"; return; }
	body "$_t/$SUBR" nv_dma_release_sgt "$TMPD/rl.c" || { echo "O3: no nv_dma_release_sgt"; return; }
	grep -q 'nvpi_os_release(' "$TMPD/rl.c" || { echo "O3: nv_dma_release_sgt does not drop the owner"; return; }
	body "$_t/$OSF" nvpi_os_release "$TMPD/or.c" && grep -q 'nvpi_release(' "$TMPD/or.c" || { echo "O3: nvpi_os_release does not drop the owner through the core"; return; }
	# O4
	grep -Eq '(^|[[:space:]])nv_import_pages([[:space:]\\]|$)' "$_t/$MKF" && grep -Eq '(^|[[:space:]])nv_unimport_pages([[:space:]\\]|$)' "$_t/$MKF" || {
		echo "O4: nvidia.ko does not export nv_import_pages and nv_unimport_pages"; return; }
	grep -Eq '^SRCS\+=[[:space:]]*nv_pageimport_os\.c' "$_t/$MKF" || { echo "O4: the nvidia/Makefile does not build nv_pageimport_os.c"; return; }
	for _f in $SUBR $OSC $OSF; do
		grep -q '"nv_pageimport.h"' "$_t/$_f" || { echo "O4: $_f does not include the core header"; return; }
	done
	grep -q 'nv_pageimport.h' "$_t/$DMABUF" "$_t/$DMABUFH" || { echo "O4: nvidia-drm does not include the core header"; return; }
	# no preprocessor line but #include may be added to the nvidia-drm sources by the patches: a #define of a name the
	# glue checks rely on (a macro for nvpi_gate_quiesce, SI_ORDER_LAST, nv_drm_pi_quiesce) or an #if 0 copy of a
	# function would defeat every check below, which read the text and compile the extracted functions
	for _f in $DMABUF $DMABUFH $LKPI $DRV; do
		[ -f "$PRISTINE/$_f" ] && [ -f "$_t/$_f" ] || { echo "D6: cannot compare $_f with the pristine source (a file is missing: $PRISTINE/$_f)"; return; }
		pp_lines "$PRISTINE/$_f" > "$TMPD/pp-a.c"; pp_lines "$_t/$_f" > "$TMPD/pp-b.c"
		diff "$TMPD/pp-a.c" "$TMPD/pp-b.c" > "$TMPD/pp-diff.txt"; [ $? -le 1 ] || { echo "D6: diff of $_f against the pristine source failed"; return; }
		_pp=$(grep '^>' "$TMPD/pp-diff.txt" | grep -E '^>[[:space:]]*(#|%:)' | grep -vE '^>[[:space:]]*(#|%:)[[:space:]]*include')
		[ -z "$_pp" ] || { echo "D6: the patches add a preprocessor line other than #include to $_f ($(echo "$_pp" | head -1)): a macro or an #if can change what the checked functions mean"; return; }
		case $_f in
		$LKPI|$DRV)
			# an asm statement or label can name a symbol by a string.  This refusal reads the spliced text and is a
			# first, best-effort layer (__weak_reference and __sym_compat expand to asm without the word); the object
			# check of gate_ast reads the symbols and is the authority
			_asm=$(grep '^>' "$TMPD/pp-diff.txt" | grep -E '(^|[^A-Za-z0-9_])(__)?asm(__)?([^A-Za-z0-9_]|$)' | head -1)
			[ -z "$_asm" ] || { echo "D6: the patches add an asm statement or label to $_f ($_asm): it can name a gate function's symbol by a string"; return; }
			;;
		esac
	done
	# the core header is part of what the checks read: its preprocessor lines are pinned to the list below, so a
	# #define of a gate function under an #ifdef _KERNEL (which no kernel-less test would see) is caught
	[ -f "$_t/_core/nv_pageimport.h" ] || { echo "D6: no copy of the core header in the tree under test"; return; }
	pp_lines "$_t/_core/nv_pageimport.h" | grep -E '^[[:space:]]*(#|%:)' | sed -E 's/[[:space:]]+/ /g; s/^ //; s/ $//' > "$TMPD/core-pp.txt"
	cat > "$TMPD/core-pp.want" <<'CORE_PP_END'
#ifndef _NV_PAGEIMPORT_H_
#define _NV_PAGEIMPORT_H_
#ifndef NULL
#define NULL ((void *)0)
#endif
#define NVPI_MAX_BYTES (1ULL << 32)
#define NVPI_STATUS_RETRY 3U
#define NVPI_STATUS_REFUSED 0x56U
#define NVPI_DESC_MAGIC 0x0000474232305049ULL
#define NVPI_DIRTY_SPIN_BUDGET 100
#define NVPI_DIRTY_SPIN_US 10
#endif
CORE_PP_END
	cmp -s "$TMPD/core-pp.txt" "$TMPD/core-pp.want" || { echo "D6: the preprocessor lines of nv_pageimport.h are not the pinned list: $(diff "$TMPD/core-pp.want" "$TMPD/core-pp.txt" | head -2 | tr '\n' ' ')"; return; }
	# no trigraph in anything the patches add, in the OS file or in the core header: phase 1 would turn ??= into a
	# # (a directive the checks above never saw) when the build asks for it.  The files built from the patches are
	# compared with the pristine ones (what a patch adds, whatever the patch file is called), and the patch files
	# themselves are read as well, because a hunk that does not end up in a compared file is still a defect.
	for _f in $DMABUF $DMABUFH $LKPI $DRV $SUBR $OSC $MKF; do
		_tri=$(trigraph_added "$PRISTINE/$_f" "$_t/$_f"); _rc=$?
		[ "$_rc" -eq 0 ] || { echo "D6: cannot compare $_f with the pristine source for trigraphs (diff failed)"; return; }
		[ -z "$_tri" ] || { echo "D6: the patches add a trigraph to $_f ($_tri)"; return; }
	done
	for _f in $OSMEM $KAPIC; do
		_tri=$(trigraph_added "$OGKMSRC/$_f" "$_t/ogkm/$_f"); _rc=$?
		[ "$_rc" -eq 0 ] || { echo "D6: cannot compare $_f with the pristine source for trigraphs (diff failed)"; return; }
		[ -z "$_tri" ] || { echo "D6: the patches add a trigraph to $_f ($_tri)"; return; }
	done
	for _f in nvidia/nv_pageimport_os.c _core/nv_pageimport.h; do
		_tri=$(trigraph_added /dev/null "$_t/$_f"); _rc=$?
		[ "$_rc" -eq 0 ] || { echo "D6: cannot read $_f for trigraphs (diff failed)"; return; }
		[ -z "$_tri" ] || { echo "D6: $_f holds a trigraph ($_tri)"; return; }
	done
	. "$repo/tests/patch_lib.sh"
	set --
	for _e in $(series_list "$repo/patches/freebsd"); do set -- "$@" "$repo/patches/freebsd/$_e"; done
	[ -f "$1" ] || { echo "D6: no patch files to read for trigraphs (patches/freebsd/series names nothing)"; return; }
	_pl=$(cat "$@" | grep '^+')
	set --
	for _e in $(series_list "$repo/patches/ogkm"); do set -- "$@" "$repo/patches/ogkm/$_e"; done
	[ -f "$1" ] || { echo "D6: no patch files to read for trigraphs (patches/ogkm/series names nothing)"; return; }
	_pl="$_pl
$(cat "$@" | grep '^+')"
	_tri=$(printf '%s\n' "$_pl" | grep -E "$TRIGRAPH_RE" | head -1)
	[ -z "$_tri" ] || { echo "D6: a patch adds a trigraph ($_tri)"; return; }
	# the three gate functions are declared once, as externs in the lkpi file, and defined nowhere else: a definition
	# of the same name before the extern (a static stub, which the extern then agrees with) would shadow the real
	# function for every call below it.  No declarator shapes are matched (style(9) puts the type on its own line, a
	# name may be parenthesised, a function pointer, an attribute, a typedef or a comment can all sit between the
	# type and the name): every whole-token occurrence of the gate names (tests/data/gate_names.txt) in lkpi.c and
	# drv.c, after splicing, comment removal, string emptying and flattening, must be one of the pinned ones below,
	# with the pinned count.  A new call shape goes into the list on purpose.  What this cannot see (a name made by
	# token pasting) gate_ast() reads in the AST.
	gate_pins
	gate_occurrences "$_t/$LKPI" > "$TMPD/gate-occ-lkpi.txt" || { echo "D6: the gate names cannot be read from $GATE_NAMES"; return; }
	gate_occurrences "$_t/$DRV" > "$TMPD/gate-occ-drv.txt" || { echo "D6: the gate names cannot be read from $GATE_NAMES"; return; }
	cmp -s "$TMPD/gate-occ-lkpi.txt" "$TMPD/gate-occ-lkpi.want" || { echo "D6: the uses of the gate names in $LKPI are not the pinned list: $(diff "$TMPD/gate-occ-lkpi.want" "$TMPD/gate-occ-lkpi.txt" | head -3 | tr '\n' ' ')"; return; }
	cmp -s "$TMPD/gate-occ-drv.txt" "$TMPD/gate-occ-drv.want" || { echo "D6: the uses of the gate names in $DRV are not the pinned list: $(diff "$TMPD/gate-occ-drv.want" "$TMPD/gate-occ-drv.txt" | head -3 | tr '\n' ' ')"; return; }
	# D6 behaviour: the REAL functions of the patched sources, compiled against the core with stubs
	# (tests/data/nvidia_drm_glue_harness.c): the spin lock is a flag the gate decisions assert, the GEM
	# reference, the device destroy and the pdev detach are counters.
	_g="$TMPD/glue"; rm -rf "$_g"; mkdir -p "$_g"
	strip_comments "$_t/$DMABUF" "$_g/dma-nocomment.c"
	grep -E '^static (struct nvpi_gate __nv_drm_pi_gate;|DEFINE_SPINLOCK\(__nv_drm_pi_gate_lock\);)' "$_g/dma-nocomment.c" > "$_g/glue_decls.h"
	[ "$(wc -l < "$_g/glue_decls.h" | tr -d ' ')" = 2 ] || { echo "D6: the gate and its lock are not declared as the harness expects"; return; }
	: > "$_g/glue_funcs.h"
	# the list is "<file> <function>[|<return type line>]": the extractor starts at the line that holds the
	# function name, so a type written on the line before it is given after the bar
	for _fn in "$DMABUF nv_drm_pi_live_holds" "$DMABUF nv_drm_pi_quiesce" "$DMABUF nv_drm_pi_keep" "$DMABUF __nv_drm_gem_dma_buf_pi_hold" "$DMABUF __nv_drm_gem_dma_buf_pi_release" "$LKPI nv_drm_pi_guard_handler|static int" "$LKPI nv_bsd_drm_exit" "$DRV nv_drm_remove_devices"; do
		_pre=${_fn#*|}; [ "$_pre" = "$_fn" ] && _pre=
		_fn=${_fn%%|*}
		_file=${_fn% *}; _name=${_fn#* }
		body "$_t/$_file" "$_name" "$_g/one.c" || { echo "D6: the harness cannot extract $_name"; return; }
		if head -1 "$_g/one.c" | grep -Eq "^[[:space:]]*${_name}[[:space:]]*\("; then printf '%s\n' "$_pre" >> "$_g/glue_funcs.h"; fi
		cat "$_g/one.c" >> "$_g/glue_funcs.h"
		echo >> "$_g/glue_funcs.h"
	done
	cc -std=gnu11 -w -I"$repo/driver/core/pageimport" -I"$_g" -o "$_g/harness" "$repo/tests/data/nvidia_drm_glue_harness.c" 2> "$_g/cc.err" || { echo "D6: the glue harness does not compile against these sources: $(head -2 "$_g/cc.err" | tr '\n' ' ')"; return; }
	"$_g/harness" > "$_g/out.txt" 2>&1
	_gf=$(grep '^FAIL' "$_g/out.txt" | head -1)
	[ -z "$_gf" ] || { echo "D6 behaviour: ${_gf#FAIL }"; return; }
	grep -q '^glue ok' "$_g/out.txt" || { echo "D6: the glue harness did not finish: $(tail -1 "$_g/out.txt")"; return; }
	# the exporter reference is held across the failure points: the caller creates the GEM object whatever the import returns
	body "$_t/$DMABUF" nv_drm_gem_prime_import_sg_table "$TMPD/imp2.c" || { echo "D4: no import function"; return; }
	_mid=$(awk '/__nv_drm_gem_dma_buf_import_pages\(/ { on = 1 } /nv_drm_gem_object_init\(/ { on = 0 } on' "$TMPD/imp2.c")
	case $_mid in *return*|*nv_drm_free\(nv_dma_buf\)*|*ERR_PTR*|*goto*) echo "D4: the GEM object is not created after every import result, so the exporter reference taken at import could leak"; return ;; esac
	# the exporter reference is dropped in exactly one place, the free of the GEM object (comments stripped)
	strip_comments "$_t/$DMABUF" "$TMPD/dmabuf-nocomment.c"
	[ "$(grep -c 'nvpi_life_drop(' "$TMPD/dmabuf-nocomment.c")" -eq 1 ] || { echo "D4: nvpi_life_drop( does not appear exactly once in nvidia-drm-gem-dma-buf.c"; return; }
	body "$_t/$DMABUF" __nv_drm_gem_dma_buf_free "$TMPD/fr2.c" && grep -q 'nvpi_life_drop(' "$TMPD/fr2.c" || { echo "D4: the one nvpi_life_drop( is not in the free of the GEM object"; return; }
	# D6: an RM file descriptor that holds an export calls back into this module: a gate refuses the unload while one is held
	body "$_t/$DMABUF" __nv_drm_gem_dma_buf_pi_hold "$TMPD/h6.c" && grep -q 'spin_lock(&__nv_drm_pi_gate_lock)' "$TMPD/h6.c" && grep -q 'nvpi_gate_hold(&__nv_drm_pi_gate)' "$TMPD/h6.c" || { echo "D6: the hold the RM takes on an export does not go through the closing gate under its lock"; return; }
	before "$TMPD/h6.c" 'nvpi_gate_hold(' 'drm_gem_object_get(' || { echo "D6: the GEM reference is taken before the gate agreed"; return; }
	body "$_t/$DMABUF" __nv_drm_gem_dma_buf_pi_release "$TMPD/r6.c" && grep -q 'nv_drm_gem_object_unreference_unlocked(' "$TMPD/r6.c" || { echo "D6: no release"; return; }
	grep -q 'gate_drop\|atomic_\|holds' "$TMPD/r6.c" && { echo "D6: this module counts the hold down itself: the core does it in nvidia.ko after the release has returned"; return; }
	grep -Eq 'pi_desc\.gate[[:space:]]*=[[:space:]]*&__nv_drm_pi_gate;' "$_t/$DMABUF" || { echo "D6: the descriptor does not carry the gate, so the release is never counted down"; return; }
	body "$_t/$DMABUF" nv_drm_pi_quiesce "$TMPD/q6.c" && grep -q 'spin_lock(' "$TMPD/q6.c" && grep -q 'nvpi_gate_quiesce(&__nv_drm_pi_gate)' "$TMPD/q6.c" && grep -q 'EBUSY' "$TMPD/q6.c" || { echo "D6: the quiesce is not the gate's, under the lock, answering EBUSY"; return; }
	strip_comments "$TMPD/h6.c" "$TMPD/h6s.c"; strip_comments "$TMPD/q6.c" "$TMPD/q6s.c"
	before "$TMPD/q6s.c" 'spin_lock(' 'nvpi_gate_quiesce(' && before "$TMPD/q6s.c" 'nvpi_gate_quiesce(' 'spin_unlock(' || { echo "D6: the quiesce does not decide between the lock and the unlock"; return; }
	before "$TMPD/h6s.c" 'spin_lock(' 'nvpi_gate_hold(' && before "$TMPD/h6s.c" 'nvpi_gate_hold(' 'spin_unlock(' || { echo "D6: the hold does not decide between the lock and the unlock"; return; }
	awk '/if \(rc != 0\) \{/ { on = 1; next } on && /\}/ { exit } on { gsub(/[[:space:]]/, ""); print }' "$TMPD/h6s.c" | tr -d '\n' | grep -qx 'returnrc;' || { echo "D6: a refused hold does more than return (a reference taken for an export that was refused leaks)"; return; }
	body "$_t/$DMABUF" nv_drm_pi_keep "$TMPD/k6.c" && grep -q 'spin_lock(' "$TMPD/k6.c" && grep -q 'nvpi_gate_keep(&__nv_drm_pi_gate)' "$TMPD/k6.c" || { echo "D6: no way to mark the devices as kept, so a later unload is not refused for good"; return; }
	grep -q 'nv_drm_pi_live_holds' "$_t/$DMABUFH" && grep -q 'nv_drm_pi_quiesce' "$_t/$DMABUFH" || { echo "D6: the gate functions are not declared for the other files of nvidia-drm"; return; }
	strip_comments "$_t/$LKPI" "$TMPD/lkpi-nocomment.c"
	tr '\n' ' ' < "$TMPD/lkpi-nocomment.c" > "$TMPD/lkpi-flat.c"
	[ "$(grep -o 'DECLARE_MODULE(nvidia_drm_pi_guard,' "$TMPD/lkpi-flat.c" | wc -l | tr -d ' ')" = 1 ] || { echo "D6: the guard module is not declared exactly once outside comments"; return; }
	# the unload order: a file's modules unload in the reverse of their load order, so the guard must LOAD after the driver module
	_dm=$(grep -Eo 'DECLARE_MODULE\(nvidia_drm_pi_guard,[^)]*\)' "$TMPD/lkpi-flat.c" | head -1)
	[ -n "$_dm" ] || { echo "D6: there is no second module that can refuse the unload (LKPI_DRIVER_MODULE cannot)"; return; }
	_gsub=$(echo "$_dm" | sed -E 's/.*,[[:space:]]*(SI_SUB_[A-Z_]+)[[:space:]]*,.*/\1/')
	_gord=$(echo "$_dm" | sed -E 's/.*,[[:space:]]*(SI_ORDER_[A-Z_]+)[[:space:]]*\).*/\1/')
	_gsubv=$(kval "$_gsub"); _gordv=$(kval "$_gord")
	[ -n "$_gsubv" ] && [ -n "$_gordv" ] || { echo "D6: the guard's order $_gsub/$_gord is not a value of sys/kernel.h"; return; }
	grep -q 'LKPI_DRIVER_MODULE(nvidia_drm,' "$_t/$LKPI" || { echo "D6: the driver module is no longer LKPI_DRIVER_MODULE(nvidia_drm, ...)"; return; }
	# LKPI_DRIVER_MODULE registers at SI_SUB_DRIVERS, SI_ORDER_ANY
	_dsub=$(kval SI_SUB_DRIVERS); _dord=$(kval SI_ORDER_ANY)
	_r=$("$TMPD/ordermodel" "$_gsubv" "$_gordv" "$_dsub" "$_dord" 1 1)
	[ "$_r" = "rc=16 teardown=0" ] || { echo "D6: kldunload -f with an export held runs the driver teardown before the guard can refuse ($_r): the guard must load AFTER the driver module (unload order is the reverse of load order)"; return; }
	_r=$("$TMPD/ordermodel" "$_gsubv" "$_gordv" "$_dsub" "$_dord" 1 0)
	[ "$_r" = "rc=16 teardown=0" ] || { echo "D6: a plain kldunload with an export held runs the driver teardown ($_r)"; return; }
	_r=$("$TMPD/ordermodel" "$_gsubv" "$_gordv" "$_dsub" "$_dord" 0 1)
	[ "$_r" = "rc=0 teardown=1" ] || { echo "D6: an unload with no export held does not run the teardown ($_r)"; return; }
	body "$_t/$LKPI" nv_drm_pi_guard_handler "$TMPD/g6.c" || { echo "D6: no guard handler"; return; }
	tr '\n' ' ' < "$TMPD/g6.c" | grep -Eq 'case MOD_QUIESCE:[[:space:]]*if \(nv_drm_pi_quiesce\(&held, &kept\) != 0\) \{.*return EBUSY;[[:space:]]*\}[[:space:]]*return 0;[[:space:]]*case MOD_UNLOAD:.*if \(nv_drm_pi_quiesce\(&held, &kept\) != 0\) \{.*return EBUSY;' || { echo "D6: MOD_QUIESCE does not take the gate and MOD_UNLOAD does not refuse while an export is held"; return; }
	grep -q 'printf("nvidia_drm: unload refused' "$TMPD/g6.c" || { echo "D6: a refused unload is silent"; return; }
	# the real teardown path on FreeBSD: nv_bsd_drm_exit -> nv_drm_exit -> nv_drm_remove_devices
	body "$_t/$DRV" nv_drm_remove_devices "$TMPD/rm6.c" || { echo "D6: no nv_drm_remove_devices"; return; }
	awk '/nv_drm_pi_live_holds\(\) > 0\) \{/ { on = 1 } on { print } on && /^    \}/ { exit }' "$TMPD/rm6.c" > "$TMPD/rm6b.c"
	grep -Eq '^[[:space:]]+return;' "$TMPD/rm6b.c" || { echo "D6: nv_drm_remove_devices destroys the devices while an export is still open"; return; }
	strip_comments "$TMPD/rm6.c" "$TMPD/rm6s.c"
	[ "$(awk '/struct nv_drm_device \*nv_dev;/ { on = 1; next } on && NF { print; exit }' "$TMPD/rm6s.c" | sed -E 's/^[[:space:]]+//')" = 'if (nv_drm_pi_live_holds() > 0) {' ] || { echo "D6: the first statement of nv_drm_remove_devices is not the plain test of the live holds (a disabled form such as if (0) is refused)"; return; }
	grep -q 'nv_drm_pi_keep();' "$TMPD/rm6b.c" || { echo "D6: nv_drm_remove_devices does not mark the devices as kept"; return; }
	before "$TMPD/rm6.c" 'nv_drm_pi_live_holds() > 0' 'nv_drm_pop_device()' || { echo "D6: nv_drm_remove_devices pops devices before it asks about the exports"; return; }
	body "$_t/$LKPI" nv_bsd_drm_exit "$TMPD/ex6.c" || { echo "D6: no nv_bsd_drm_exit"; return; }
	before "$TMPD/ex6.c" 'nv_drm_exit()' 'nv_drm_pi_live_holds() > 0' || { echo "D6: nv_bsd_drm_exit does not ask about the exports after the common teardown"; return; }
	strip_comments "$TMPD/ex6.c" "$TMPD/ex6s.c"
	[ "$(awk '/nv_drm_exit\(\);/ { on = 1; next } on && NF { print; exit }' "$TMPD/ex6s.c" | sed -E 's/^[[:space:]]+//')" = 'if (nv_drm_pi_live_holds() > 0) {' ] || { echo "D6: the statement after nv_drm_exit() in nv_bsd_drm_exit is not the plain test of the live holds"; return; }
	awk '/nv_drm_pi_live_holds\(\) > 0\) \{/ { on = 1 } on { print } on && /^    \}/ { exit }' "$TMPD/ex6.c" | grep -q 'nv_drm_pi_keep();' || { echo "D6: nv_bsd_drm_exit does not mark the devices as kept"; return; }
	before "$TMPD/ex6.c" 'nv_drm_pi_live_holds() > 0' 'linux_pci_detach_device(' || { echo "D6: nv_bsd_drm_exit frees the pdevs the attachment uses without asking about the exports"; return; }
	awk '/nv_drm_pi_live_holds\(\) > 0\) \{/ { on = 1 } on { print } on && /^    \}/ { exit }' "$TMPD/ex6.c" | grep -Eq '^[[:space:]]+return;' || { echo "D6: nv_bsd_drm_exit frees the pdevs even with an export open"; return; }
	# the AST of the two sources, last because it parses them with the module's flags (about a second each); the
	# answer must be the word AST-OK, so a check that died before it is a defect and never reads as clean
	_ast=$(gate_ast_both "$_t")
	[ "$_ast" = AST-OK ] || { echo "${_ast:-D6: the AST check of the gate names printed nothing}"; return; }
}

