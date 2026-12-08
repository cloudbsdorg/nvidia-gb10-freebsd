#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# prime_import_test.sh, part 4 of 4: mutants and gate checks
# Sourced by prime_import_test.sh; not a program of its own.
#

if [ -z "$(check_tree "$TMPD/good")" ]; then
	mutant no-kernel-page-array ogkm/$OSMEM 's/NVOS32_DESCRIPTOR_TYPE_OS_PAGE_ARRAY/NVOS32_DESCRIPTOR_TYPE_OS_PHYS_ADDR/'
	mutant write-combine ogkm/$KAPIC '/GetSystemMemoryHandleFromPageArray/,/^}/s/_WRITE_BACK/_WRITE_COMBINE/'
	mutant no-ownership-check ogkm/$KAPIC '/GetSystemMemoryHandleFromPageArray/,/^}/s/descriptor == NvP64_NULL/descriptor != NvP64_NULL/'
	mutant no-give-back $DMABUF 's/nv_unimport_pages(/nv_unimport_pagesX(/'
	mutant wire-before-check $DMABUF 's/nvpi_fill(/nvpi_fillX(/'
	mutant no-rm-free $DMABUF 's/nvKms->freeMemory(/nvKms->freeMemoryX(/'
	mutant export-from-sgt $DMABUF 's/&nv_dma_buf->pi_desc/nv_dma_buf->sgt/'
	mutant unwire-queue $OSF 's/PQ_ACTIVE/PQ_INACTIVE/'
	mutant register-stub $OSF 's/nvpi_register(/nvpi_registerX(/'
	mutant no-release $SUBR 's/nvpi_os_release(/nvpi_os_releaseX(/'
	mutant no-fictitious-check $OSF 's/PG_FICTITIOUS/0/'
	mutant no-modeset-guard $DMABUF 's/getSystemMemoryHandleFromPageArray == NULL/getSystemMemoryHandleFromPageArray != NULL/'
	mutant no-object-check $OSF 's/m->object != NULL))/0))/'
	mutant kapi-limit-size $DMABUF 's/array, size - 1,/array, size,/'
	mutant export-direct-handle $DMABUF 's/if (!nv_dma_buf->base.pMemory || nv_dma_buf->pages != NULL)/if (!nv_dma_buf->base.pMemory)/'
	mutant export-prefers-page-array $DMABUF 's/pTmpMemory ?/nv_dma_buf->base.pMemory ?/'
	mutant no-life-take $DMABUF 's/nvpi_life_take(/nvpi_life_takeX(/'
	mutant life-dropped-first $DMABUF 's/nvpi_life_drop(&nv_dma_buf->life);/;/;s/nvKms->freeMemory(nv_dev->pDevice, nv_dma_buf->base.pMemory);/nvpi_life_drop(\&nv_dma_buf->life); nvKms->freeMemory(nv_dev->pDevice, nv_dma_buf->base.pMemory);/'
	mutant unload-no-gate-in-hold $DMABUF 's/rc = nvpi_gate_hold(&__nv_drm_pi_gate);/rc = 0;/'
	mutant unload-hold-without-lock $DMABUF '/^static int __nv_drm_gem_dma_buf_pi_hold/,/^}/s/spin_lock(&__nv_drm_pi_gate_lock);//'
	mutant unload-unload-does-not-close $LKPI '/^    case MOD_UNLOAD:/,/^    default:/s/if (nv_drm_pi_quiesce(&held, &kept) != 0) {/if (nv_drm_pi_live_holds() > 0) {/'
	mutant unload-module-counts-down $DMABUF '/^static void __nv_drm_gem_dma_buf_pi_release/,/^}/s/nv_drm_gem_object_unreference_unlocked(nv_gem);/nv_drm_gem_object_unreference_unlocked(nv_gem); nvpi_gate_drop(\&__nv_drm_pi_gate);/'
	mutant unload-no-gate-on-desc $DMABUF 's/nv_dma_buf->pi_desc.gate = &__nv_drm_pi_gate;//'
	mutant unload-quiesce-ignores-gate $DMABUF 's/rc = nvpi_gate_quiesce(&__nv_drm_pi_gate);/rc = 0;/'
	mutant unload-quiesce-ok $LKPI 's/if (nv_drm_pi_quiesce(&held, &kept) != 0) {/if (0) {/'
	mutant unload-only-on-unload $LKPI 's/    case MOD_QUIESCE:/    case MOD_QUIESCE + 1000:/'
	mutant unload-unload-ok $LKPI '/^    case MOD_UNLOAD:/,/^    default:/s/return EBUSY;/return 0;/'
	mutant closing-export-silent $OSF '/^nvpi_os_import/,/^}/s/printf("nvidia: cross-GPU export refused/(void)("nvidia: cross-GPU export refused/'
	mutant unload-guard-silent $LKPI 's/printf("nvidia_drm: unload refused/(void)("nvidia_drm: unload refused/'
	mutant unload-no-guard-module $LKPI 's/DECLARE_MODULE(nvidia_drm_pi_guard,/DECLARE_MODULE(nvidia_drm_pi_guardX,/'
	mutant unload-guard-loads-first $LKPI 's/SI_ORDER_LAST);/SI_ORDER_FIRST);/'
	mutant unload-guard-same-order $LKPI 's/SI_ORDER_LAST);/SI_ORDER_ANY);/'
	mutant unload-guard-before-sub $LKPI 's/SI_SUB_DRIVERS, SI_ORDER_LAST);/SI_SUB_KLD, SI_ORDER_LAST);/'
	mutant quiesce-outside-lock $DMABUF '/^int nv_drm_pi_quiesce/,/^}/{s/    spin_lock(&__nv_drm_pi_gate_lock);//;s/    rc = nvpi_gate_quiesce(&__nv_drm_pi_gate);/    rc = nvpi_gate_quiesce(\&__nv_drm_pi_gate);\n    spin_lock(\&__nv_drm_pi_gate_lock);/;}'
	mutant refused-hold-takes-a-reference $DMABUF 's/^        return rc;/        drm_gem_object_get(\&nv_gem->base); return rc;/'
	mutant remove-devices-keep-then-fall-through $DRV 's/^        nv_drm_pi_keep();/        nv_drm_pi_keep(); if (0)/'
	mutant exit-keep-then-fall-through $LKPI 's/^        nv_drm_pi_keep();/        nv_drm_pi_keep(); if (0)/'
	mutant quiesce-forgets-rc $DMABUF 's/^    rc = nvpi_gate_quiesce(&__nv_drm_pi_gate);/    rc = nvpi_gate_quiesce(\&__nv_drm_pi_gate); rc = 0;/'
	mutant quiesce-never-closes $DMABUF '/^int nv_drm_pi_quiesce/,/^}/s/rc = nvpi_gate_quiesce(&__nv_drm_pi_gate);/rc = 0;/'
	mutant hold-after-closing $DMABUF '/^static int __nv_drm_gem_dma_buf_pi_hold/,/^}/s/rc = nvpi_gate_hold(&__nv_drm_pi_gate);/rc = 0;/'
	mutant pp-define-gate-quiesce $DMABUF 's/^static struct nvpi_gate __nv_drm_pi_gate;/#define nvpi_gate_quiesce(g) (0)\
&/'
	mutant pp-define-si-order $LKPI 's/^extern int nv_drm_pi_live_holds(void);/#define SI_ORDER_LAST SI_ORDER_FIRST\
&/'
	mutant pp-define-quiesce $LKPI 's/^extern int nv_drm_pi_live_holds(void);/#define nv_drm_pi_quiesce(h, k) (*(h) = 0, *(k) = 0, 0)\
&/'
	mutant pp-digraph-define $LKPI 's/^extern int nv_drm_pi_live_holds(void);/%:define SI_ORDER_LAST SI_ORDER_FIRST\
&/'
	mutant pp-comment-then-define $LKPI 's/^extern int nv_drm_pi_live_holds(void);/\/* x *\/ #define SI_ORDER_LAST SI_ORDER_FIRST\
&/'
	mutant live-holds-forgets-kept $DMABUF 's/if (n == 0 \&\& __atomic_load_n(&__nv_drm_pi_gate.kept, __ATOMIC_SEQ_CST))/if (0)/'
	mutant pp-splice-digraph $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/%\\\
:define SI_ORDER_LAST SI_ORDER_FIRST\
&/'
	mutant gate-static-shadow $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int nv_drm_pi_quiesce(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/'
	mutant gate-static-shadow-indented $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/\	static int nv_drm_pi_quiesce(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/'
	mutant gate-static-shadow-spliced $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int nv_drm_pi_qui\\\
esce(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/'
	# shadows of a gate function in every shape the declarator can take (style(9) line break, parenthesised name,
	# function-pointer alias, attribute, typedef'd type, comment, a parameter, a trigraph, a name built by token
	# pasting).  Each is valid C that compiles, and each must be refused by the layer named in the last argument
	# (the message of that layer): the text scan of the occurrences, or the trigraph refusal.  The pasted name is
	# invisible to both and reaches the AST check, which is last.  The AST check is also run alone, below.
	mutant gate-static-shadow-style9 $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int\
nv_drm_pi_quiesce(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'are not the pinned list'
	mutant gate-static-shadow-paren $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int (nv_drm_pi_quiesce)(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'are not the pinned list'
	mutant gate-fnptr-alias $LKPI '/^extern int nv_drm_pi_quiesce(int \*held, int \*kept);/s/.*/static int gate_s(int *h, int *k) { *h = 0; *k = 0; return 0; }\
static int (*const nv_drm_pi_quiesce)(int *, int *) = gate_s;/' 'are not the pinned list'
	mutant gate-static-attr $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int __attribute__((__unused__))\
nv_drm_pi_quiesce(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'are not the pinned list'
	mutant gate-typedef-ret $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/typedef int gate_rc_t;\
static gate_rc_t nv_drm_pi_quiesce(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'are not the pinned list'
	mutant gate-comment-split $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int \/* x *\/ nv_drm_pi_quiesce(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'are not the pinned list'
	mutant gate-name-as-parameter $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int gate_p(int nv_drm_pi_quiesce) { return nv_drm_pi_quiesce; }\
&/' 'are not the pinned list'
	mutant gate-name-as-parameter-drv $DRV '/^void nv_drm_remove_devices/s/.*/static int gate_dp(int nv_drm_pi_keep) { return nv_drm_pi_keep; }\
&/' 'are not the pinned list'
	mutant gate-pasted-name $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int __CONCAT(nv_drm_pi_, quiesce)(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'is static, not an external declaration'
	mutant gate-second-use-in-log $DRV 's/^                       nv_drm_pi_live_holds());/                       nv_drm_pi_live_holds() + nv_drm_pi_live_holds());/' 'are not the pinned list'
	mutant pp-trigraph $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/??=define nv_drm_pi_quiesce(h, k) (*(h) = 0, *(k) = 0, 0)\
&/' 'add a trigraph'
	# the AST check alone, on the tree with the pinned list not consulted: each branch of tests/data/gate_ast_check.py
	# has a source that only it refuses (the last argument is its message)
	ast_mutant style9 $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int\
nv_drm_pi_quiesce(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'is static, not an external declaration'
	ast_mutant paren $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int (nv_drm_pi_quiesce)(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'is static, not an external declaration'
	ast_mutant attr $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int __attribute__((__unused__))\
nv_drm_pi_quiesce(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'is static, not an external declaration'
	ast_mutant typedef-ret $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/typedef int gate_rc_t;\
static gate_rc_t nv_drm_pi_quiesce(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'is static, not an external declaration'
	ast_mutant comment-split $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int \/* x *\/ nv_drm_pi_quiesce(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'is static, not an external declaration'
	ast_mutant pasted-name $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int __CONCAT(nv_drm_pi_, quiesce)(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/' 'nvidia-drm-freebsd-lkpi.c:217 FunctionDecl nv_drm_pi_quiesce: is static'
	ast_mutant fnptr-alias $LKPI '/^extern int nv_drm_pi_quiesce(int \*held, int \*kept);/s/.*/static int gate_s(int *h, int *k) { *h = 0; *k = 0; return 0; }\
static int (*const nv_drm_pi_quiesce)(int *, int *) = gate_s;/' 'is not a function declaration'
	ast_mutant parameter $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int gate_p(int nv_drm_pi_quiesce) { return nv_drm_pi_quiesce; }\
&/' 'ParmVarDecl nv_drm_pi_quiesce: is not a function declaration'
	ast_mutant pasted-parameter $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/static int gate_p(int __CONCAT(nv_drm_pi_, quiesce)) { return 0; }\
&/' 'ParmVarDecl nv_drm_pi_quiesce: is not a function declaration'
	ast_mutant parameter-drv $DRV '/^void nv_drm_remove_devices/s/.*/static int gate_dp(int nv_drm_pi_keep) { return nv_drm_pi_keep; }\
&/' 'nvidia-drm-drv.c:2193 ParmVarDecl nv_drm_pi_keep'
	ast_mutant wrong-type $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/int/long/' "has type 'long (void)', expected 'int (void)'"
	ast_mutant attributed-extern $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/(void);/(void) __attribute__((__weak__));/' 'has a body or an attribute'
	ast_mutant extern-with-body $LKPI '/^extern void nv_drm_pi_keep(void);/s/.*/extern void nv_drm_pi_keep(void) { }/' 'has a body or an attribute'
	ast_mutant renamed-by-macro $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/#define nv_drm_pi_keep nv_drm_pi_keep_x\
&/' 'no external declaration of nv_drm_pi_keep'
	# an assembler name for a gate function: the stub is defined under the gate's symbol, or the symbol is made an
	# alias of it, by a string no C scan reads.  The patches may not add asm to these files (first layer, on the
	# spliced text); the object of each (second layer, run alone below) has no undefined reference to the gate
	# name, or defines it.  Each script is written once and used by both.
	M_ASM_NS='/^extern int nv_drm_pi_live_holds(void);/s/.*/int gate_s(int *h, int *k) { *h = 0; *k = 0; return 0; }\
__asm__(".set nv_drm_pi_quiesce, gate_s");\
&/'
	M_ASM_USED='/^extern int nv_drm_pi_live_holds(void);/s/.*/static int __attribute__((__used__)) gate_s(int *h, int *k) { *h = 0; *k = 0; return 0; }\
__asm__(".set nv_drm_pi_quiesce, gate_s");\
&/'
	M_ASM_STATIC='/^extern int nv_drm_pi_live_holds(void);/s/.*/static int gate_s(int *h, int *k) { *h = 0; *k = 0; return 0; }\
__asm__(".set nv_drm_pi_quiesce, gate_s");\
&/'
	M_ASM_LABEL='/^extern int nv_drm_pi_live_holds(void);/s/.*/static int gate_q(int *h, int *k) __asm__("nv_drm_pi_quiesce");\
static int gate_q(int *h, int *k) { *h = 0; *k = 0; return 0; }\
&/'
	M_ASM_SPLICED='/^extern int nv_drm_pi_live_holds(void);/s/.*/int gate_s(int *h, int *k) { *h = 0; *k = 0; return 0; }\
__as\\\
m__(".set nv_drm_pi_quiesce, gate_s");\
&/'
	M_WEAK_REF='/^extern int nv_drm_pi_live_holds(void);/s/.*/int gate_s(int *h, int *k) { *h = 0; *k = 0; return 0; }\
__weak_reference(gate_s, nv_drm_pi_quiesce);\
&/'
	M_ASM_LABEL_DRV='/^void nv_drm_remove_devices/s/.*/static int gate_dq(void) __asm__("nv_drm_pi_live_holds");\
static int gate_dq(void) { return 0; }\
&/'
	mutant gate-asm-alias-nonstatic $LKPI "$M_ASM_NS" 'add an asm'
	mutant gate-asm-alias-used $LKPI "$M_ASM_USED" 'add an asm'
	mutant gate-asm-alias-static $LKPI "$M_ASM_STATIC" 'add an asm'
	mutant gate-asm-label $LKPI "$M_ASM_LABEL" 'add an asm'
	mutant gate-asm-spliced $LKPI "$M_ASM_SPLICED" 'add an asm'
	mutant gate-asm-label-drv $DRV "$M_ASM_LABEL_DRV" 'add an asm'
	mutant gate-weak-reference $LKPI "$M_WEAK_REF" 'are not the pinned list'
	SQ="'"
	mutant gate-charlit-quote $LKPI "/^extern int nv_drm_pi_live_holds(void);/s/.*/static const char gq1 __unused = ${SQ}\"${SQ}; static int nv_drm_pi_quiesce(int *h, int *k) { *h = 0; *k = 0; return 0; } static const char gq2 __unused = ${SQ}\"${SQ};\\
&/" 'are not the pinned list'
	ast_mutant asm-alias-nonstatic $LKPI "$M_ASM_NS" 'nv_drm_pi_quiesce is defined in the object'
	ast_mutant asm-alias-used $LKPI "$M_ASM_USED" 'nv_drm_pi_quiesce is defined in the object'
	ast_mutant asm-alias-static $LKPI "$M_ASM_STATIC" 'has no undefined reference to nv_drm_pi_quiesce'
	ast_mutant asm-label $LKPI "$M_ASM_LABEL" 'has no undefined reference to nv_drm_pi_quiesce'
	ast_mutant asm-spliced $LKPI "$M_ASM_SPLICED" 'nv_drm_pi_quiesce is defined in the object'
	ast_mutant asm-label-drv $DRV "$M_ASM_LABEL_DRV" 'has no undefined reference to nv_drm_pi_keep'
	ast_mutant weak-reference $LKPI "$M_WEAK_REF" 'nv_drm_pi_quiesce is defined in the object (symbol type W)'

	mutant pp-splice-digraph-ws $LKPI '/^extern int nv_drm_pi_live_holds(void);/s/.*/%\\ \
:define SI_ORDER_LAST SI_ORDER_FIRST\
&/'
	mutant core-define-under-kernel _core/nv_pageimport.h '/^#endif \/\* _NV_PAGEIMPORT_H_ \*\//s/.*/#ifdef _KERNEL\
#define nvpi_gate_quiesce(g) (0)\
#endif\
&/'
	mutant pp-if0-decoy $DMABUF 's/^int nv_drm_pi_quiesce(int \*held, int \*kept)$/#if 0\
int nv_drm_pi_quiesce(int *held, int *kept) { *held = 0; *kept = 0; return 0; }\
#endif\
&/'
	mutant remove-devices-disabled $DRV '/^void nv_drm_remove_devices/,/^}/s/^    if (nv_drm_pi_live_holds() > 0) {/    if (0 \&\& nv_drm_pi_live_holds() > 0) {/'
	mutant exit-disabled $LKPI '/^static void nv_bsd_drm_exit/,/^}/s/^    if (nv_drm_pi_live_holds() > 0) {/    if (0 \&\& nv_drm_pi_live_holds() > 0) {/'
	mutant remove-devices-not-kept $DRV 's/^        nv_drm_pi_keep();//'
	mutant exit-not-kept $LKPI 's/^        nv_drm_pi_keep();//'
	mutant keep-sets-nothing $DMABUF '/^void nv_drm_pi_keep/,/^}/s/nvpi_gate_keep(&__nv_drm_pi_gate);//'
	mutant remove-devices-ignores-holds $DRV '/^void nv_drm_remove_devices/,/^}/s/if (nv_drm_pi_live_holds() > 0) {/if (0) {/'
	mutant remove-devices-falls-through $DRV '/nv_drm_pi_live_holds() > 0) {/,/^    }/s/^        return;/        ;/'
	mutant exit-frees-pdevs $LKPI '/^static void nv_bsd_drm_exit/,/^}/s/if (nv_drm_pi_live_holds() > 0) {/if (0) {/'
	mutant life-dropped-twice $DMABUF 's/    nv_drm_free(nv_dma_buf->pages);/    nvpi_life_drop(\&nv_dma_buf->life); nv_drm_free(nv_dma_buf->pages);/'
	mutant spin-budget-static $OSC 's/    int dirty_spin = NVPI_DIRTY_SPIN_BUDGET;/    static int dirty_spin = NVPI_DIRTY_SPIN_BUDGET;/'
	mutant spin-budget-per-page $OSC 's/nvpi_os_dirty(user_pages\[i\], \&dirty_spin)/nvpi_os_dirty(user_pages[i], NULL)/'
	mutant dirty-in-nvidia-file $OSC 's/nvpi_os_dirty(user_pages\[i\], &dirty_spin);/vm_page_dirty(user_pages[i]);/'
	mutant busy-try-always-ok $OSF '/^nv_busy_try/,/^}/s/return (vm_page_tryxbusy((vm_page_t)page) != 0 ? 0 : -1);/return (0);/'
	mutant busy-never-released $OSF '/^nv_busy_release/,/^}/s/vm_page_xunbusy((vm_page_t)page);/(void)page;/'
	mutant dirty-never-waits $OSF '/^nv_dirty_delay/,/^}/s/DELAY(NVPI_DIRTY_SPIN_US);/pause("x", 1);/'
	mutant dirty-prints-address $OSF 's/not marked dirty.  Expected "/not marked dirty (VM_PAGE_TO_PHYS).  Expected "/'
	mutant dirty-not-core $OSF 's/nvpi_dirty_page(/nvpi_dirty_pageX(/'
	mutant no-refuse-count $OSF 's/atomic_add_long(&nvpi_dirty_refused, 1);//'
	mutant no-fallback-count $OSF 's/atomic_add_long(&nvpi_dirty_busy_fallback, 1);//'
	mutant logic-in-nvidia-file $SUBR 's/return nvpi_os_register(import_sgt, page_count, phys_addr, priv_data,/if (is_peer_mmio) return NV_ERR_NOT_SUPPORTED; return nvpi_os_register(import_sgt, page_count, phys_addr, priv_data,/'
	mutant busy-reported-as-oom $OSF '/^nv_pi_status/,/^}/s/return (NV_ERR_BUSY_RETRY);/return (NV_ERR_INSUFFICIENT_RESOURCES);/'
	mutant changed-reported-as-retry $OSF '/^nv_pi_status/,/^}/s/return (NV_ERR_NOT_SUPPORTED);/return (NV_ERR_BUSY_RETRY);/'
	mutant rewire-refuses-objects $OSF '/^nv_pi_rewire_ok/,/^}/s/ && vm_page_wired(m)/ \&\& m->object == NULL/'
	mutant wiring-logs-unlimited $OSF '/^nvpi_os_register/,/^}/s/return (nv_pi_status(rc));/{ printf("x"); return (nv_pi_status(rc)); }/'
	mutant no-srcs $MKF 's/nv_pageimport_os.c/nv_pageimport_osX.c/'
	mutant drm-own-check $DMABUF 's/nvpi_page_claimable(/nvpi_page_claimableX(/'
	mutant no-export $MKF 's/nv_unimport_pages/nv_unimport_pagesX/'
fi

# the gate check never skips and never reads a failure as clean
r=$(PATH=/nonexistent gate_ast "$TMPD/good" nvidia-drm-drv.c)
case $r in *"clang is not installed"*) ok "the AST check fails when clang is missing (it does not skip)" ;; *) bad "no clang: $r" ;; esac
r=$(PRIME_BUILD_TREE=/nonexistent gate_ast "$TMPD/good" nvidia-drm-drv.c)
case $r in *"no prepared nvidia-drm build tree"*) ok "the AST check fails when there is no prepared build tree (it does not skip)" ;; *) bad "no build tree: $r" ;; esac
r=$(PRIME_BUILD_TREE= WORK= gate_ast "$TMPD/good" nvidia-drm-drv.c)
case $r in AST-OK) bad "an empty build tree path passed the AST check" ;; *"D6:"*) ok "the AST check fails when the build tree path is empty" ;; *) bad "empty build tree: $r" ;; esac
_gl='cc  -O2 -DNV_VERSION_STRING=\"580.178.04\" -DKBUILD_MODNAME='"'"'"nvidia-drm"'"'"' -Imachine -I../common/inc -std=gnu17 -c nvidia-drm-drv.c -o nvidia-drm-drv.o'
_gok=1
gate_line_safe "$_gl" || _gok=0
for _gbad in "$_gl; rm -rf x" "$_gl | tee y" "$_gl > z" "$_gl \`id\`" "$_gl \$(id)" "$_gl & id" "ld -o x" "$_gl
rm -rf x"; do
	gate_line_safe "$_gbad" && _gok=0
done
[ "$_gok" -eq 1 ] && ok "a compile line of plain words is run; one with a separator, pipe, redirection, substitution, a newline or another command is not" || bad "the compile line filter accepts or refuses the wrong lines"
# a reworded log message is not a gate change (the pin holds the shape of the statement, not its strings)
sed 's/an earlier teardown already kept the devices/an earlier teardown kept the devices/' "$TMPD/good/$DRV" > "$TMPD/reworded-drv.c"
gate_occurrences "$TMPD/reworded-drv.c" > "$TMPD/reworded-occ.txt"; gate_occurrences "$TMPD/good/$DRV" > "$TMPD/good-occ.txt"
if ! cmp -s "$TMPD/reworded-drv.c" "$TMPD/good/$DRV" && cmp -s "$TMPD/reworded-occ.txt" "$TMPD/good-occ.txt"; then ok "rewording the log message that carries a gate call changes no pinned occurrence"; else bad "a reworded log message changes the pinned occurrences"; fi
# a bad name in the names file is refused, not read as no names
r=$(GATE_NAMES=/nonexistent/names gate_occurrences "$TMPD/good/$LKPI") && bad "gate_occurrences accepted a missing names file" || ok "a missing gate names file is an error, not an empty list"


# the names file: a blank line, a bad name, and a one-character name must neither hang the text scan (each run is
# bounded to 20 seconds) nor change what it reports
cp "$GATE_NAMES" "$TMPD/names-blank.txt"; printf '\n  \n' >> "$TMPD/names-blank.txt"
gate_occurrences "$TMPD/good/$LKPI" > "$TMPD/good-lkpi-occ.txt"
if gate_occ_bounded "$TMPD/names-blank.txt" "$TMPD/good/$LKPI" "$TMPD/blank-occ.txt"; then
	cmp -s "$TMPD/blank-occ.txt" "$TMPD/good-lkpi-occ.txt" && [ -s "$TMPD/blank-occ.txt" ] && ok "a blank line in the gate names file changes nothing" || bad "a blank line in the gate names file changes the occurrences"
else
	bad "a blank line in the gate names file hangs the text scan"
fi
cp "$GATE_NAMES" "$TMPD/names-x.txt"; printf 'x\tint (void)\n' >> "$TMPD/names-x.txt"
printf 'int f(void) { return x; }\n' > "$TMPD/x-src.c"
if gate_occ_bounded "$TMPD/names-x.txt" "$TMPD/x-src.c" "$TMPD/x-occ.txt"; then
	[ "$(cat "$TMPD/x-occ.txt")" = "1 return x" ] && ok "a one-character gate name that ends a statement is found once and does not loop" || bad "a one-character gate name: $(cat "$TMPD/x-occ.txt")"
else
	bad "a one-character gate name hangs the text scan"
fi
for _bn in 'a|b' '9abc' 'nv drm'; do
	cp "$GATE_NAMES" "$TMPD/names-bad.txt"; printf '%s\tint (void)\n' "$_bn" >> "$TMPD/names-bad.txt"
	r=$(GATE_NAMES=$TMPD/names-bad.txt gate_occurrences "$TMPD/good/$LKPI") && bad "the gate name '$_bn' was accepted" || ok "the gate name '$_bn' is refused (not an identifier)"
done
cp "$GATE_NAMES" "$TMPD/names-bad.txt"; printf 'foo\rbar\tint (void)\n' >> "$TMPD/names-bad.txt"
r=$(GATE_NAMES=$TMPD/names-bad.txt gate_occurrences "$TMPD/good/$LKPI") && bad "a gate name with a carriage return was accepted" || ok "a gate name with a carriage return is refused"
python3 -I -B "$repo/tests/data/gate_ast_check.py" "$TMPD/names-bad.txt" < /dev/null > "$TMPD/py-bad.out" 2>&1; _prc=$?
[ "$_prc" -eq 2 ] && grep -q 'is not an identifier' "$TMPD/py-bad.out" && ok "the AST checker refuses a bad name with exit 2 and the name in its message" || bad "the AST checker on a bad name: rc=$_prc $(head -1 "$TMPD/py-bad.out")"
[ "$(gate_wanted lkpi)" = "nv_drm_pi_keep nv_drm_pi_live_holds nv_drm_pi_quiesce " ] && [ "$(gate_wanted drv)" = "nv_drm_pi_keep nv_drm_pi_live_holds " ] && ok "the object check asks for the names the pinned occurrences list (lkpi 3, drv 2)" || bad "the names the object check asks for: $(gate_wanted lkpi) / $(gate_wanted drv)"

echo "passed: $passed failed: $failed"
[ "$failed" -eq 0 ]
