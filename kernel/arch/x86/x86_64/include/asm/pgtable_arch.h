#ifndef _X86_PGTABLE_ARCH_H_
#define _X86_PGTABLE_ARCH_H_

#include <stddef.h>

/*
 * x86_64 page tables have 4 levels, 512 entries each.
 */
typedef unsigned long pgd_t;
typedef unsigned long pud_t;
typedef unsigned long pmd_t;
typedef unsigned long pte_t;

#define PTRS_PER_PGD			512
#define PTRS_PER_PUD			512
#define PTRS_PER_PMD			512
#define PTRS_PER_PTE			512
#define PGD_ORDER			0					/* a page directory uses 2^PGD_ORDER pages */
#define PGDIR_SHIFT			39
#define PUD_SHIFT			30
#define PMD_SHIFT			21

/* memory layout */
#define USER_START			0x0000000000010000UL			/* user code, data and heap : from 64 KB */
#define UMAP_START			0x0000100000000000UL			/* user memory map : from 16 TB to 128 TB */
#define UMAP_END			0x00007FFFF0000000UL
#define USTACK_START			0x00007FFFFFFFF000UL			/* user stack */
#define PAGE_OFFSET			0xFFFF888000000000UL			/* all physical memory */
#define KPAGE_START			(PAGE_OFFSET)
#define KPAGE_END			0xFFFFC88000000000UL
#define KZONE_END			0x0000000100000000UL			/* end of kernel pages = 4 GB : devices only have 32 bits DMA addresses */
#define PHYS_MEM_MAX			0x0000000800000000UL			/* 32 GB : pages array must fit in the first GBs */
#define PKMAP_BASE			0xFFFFFE0000000000UL			/* not used : high memory is always mapped */
#define KERNEL_BASE			0xFFFFFFFF80000000UL			/* kernel code and data (see link.ld) */

/* all physical memory is mapped in kernel space : high pages are just out of reach of devices */
#define HIGHMEM_MAPPED			1

/* device memory is mapped with physical memory */
#define IOREMAP_ADDR(phys)		((unsigned long) __va(phys))

/* physical address of a kernel symbol */
#define __pa_symbol(sym)		((unsigned long) (sym) - KERNEL_BASE)

#define pgd_none(pgd)			(!(pgd))
#define pud_none(pud)			(!(pud))

#define pgd_index(addr)			(((addr) >> PGDIR_SHIFT) & (PTRS_PER_PGD - 1))
#define pud_index(addr)			(((addr) >> PUD_SHIFT) & (PTRS_PER_PUD - 1))
#define pmd_index(addr)			(((addr) >> PMD_SHIFT) & (PTRS_PER_PMD - 1))
#define pud_offset(pgd, addr)		((pud_t *) __va(*(pgd) & PAGE_MASK) + pud_index(addr))
#define pmd_offset(pud, addr)		((pmd_t *) __va(*(pud) & PAGE_MASK) + pmd_index(addr))
#define pud_free(pud)			free_page(pud)
#define pmd_free(pmd)			free_page(pmd)

/* defined in arch/x86/x86_64/paging.c */
pud_t *pud_alloc(pgd_t *pgd, unsigned long address);
pmd_t *pmd_alloc(pud_t *pud, unsigned long address);

#endif
