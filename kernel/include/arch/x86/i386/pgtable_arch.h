#ifndef _X86_PGTABLE_ARCH_H_
#define _X86_PGTABLE_ARCH_H_

/*
 * i386 page tables have 2 levels : page upper directory and page middle directory are folded into page directory.
 */
typedef unsigned long pgd_t;
typedef unsigned long pud_t;
typedef unsigned long pmd_t;
typedef unsigned long pte_t;

#define PTRS_PER_PGD			1024
#define PTRS_PER_PUD			1
#define PTRS_PER_PMD			1
#define PTRS_PER_PTE			1024
#define PGD_ORDER			0					/* a page directory uses 2^PGD_ORDER pages */
#define PGDIR_SHIFT			22
#define PUD_SHIFT			22
#define PMD_SHIFT			22

/* memory layout */
#define PAGE_OFFSET			0xC0000000
#define KCODE_START			0x00000000				/* kernel code : from 0 to 4 MB */
#define KCODE_END			0x00400000
#define UMAP_START			0x40000000				/* user memory map : from 1 GB to 3 GB */
#define UMAP_END			(PAGE_OFFSET)
#define KPAGE_START			(PAGE_OFFSET)				/* kernel pages : from 3 GB to 4 GB */
#define KPAGE_END			0xF0000000
#define KZONE_END			__pa(KPAGE_END)				/* end of kernel pages : next ones are high memory */
#define PHYS_MEM_MAX			0xFFFFF000UL				/* no PAE : physical addresses have 32 bits */
#define USER_START			(KCODE_END)				/* user code, data and heap : from 4 MB */
#define USTACK_START			0xF8000000				/* user stack */
#define PKMAP_BASE			0xFF800000				/* high memory temporary mappings */

#define HIGHMEM_MAPPED			0

#define IOREMAP_ADDR(phys)		((unsigned long) (phys))

/* physical address of a kernel symbol (kernel is linked at its physical address) */
#define __pa_symbol(sym)		((unsigned long) (sym))

/* folded levels are always present */
#define pgd_none(pgd)			((void) (pgd), 0)
#define pud_none(pud)			((void) (pud), 0)

#define pgd_index(addr)			((addr) >> PGDIR_SHIFT)
#define pud_offset(pgd, addr)		((void) (addr), (pud_t *) (pgd))
#define pmd_offset(pud, addr)		((void) (addr), (pmd_t *) (pud))
#define pud_alloc(pgd, addr)		pud_offset(pgd, addr)
#define pmd_alloc(pud, addr)		pmd_offset(pud, addr)
#define pud_free(pud)			((void) (pud))
#define pmd_free(pmd)			((void) (pmd))

#endif
