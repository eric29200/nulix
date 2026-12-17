#ifndef _X86_PGTABLE_H_
#define _X86_PGTABLE_H_

#define PAGE_SHIFT			12
#define PAGE_SIZE			(1 << PAGE_SHIFT)
#define PAGE_MASK			(~(PAGE_SIZE - 1))

/* physical address <-> kernel virtual address */
#define __pa(addr)			((unsigned long)(addr) - PAGE_OFFSET)
#define __va(addr)			((void *)((unsigned long)(addr) + PAGE_OFFSET))

/*
 * Architecture header defines :
 *   - page tables types : pgd_t, pud_t, pmd_t and pte_t
 *   - page tables geometry, and how to walk in pgd, pud and pmd
 *   - memory layout (kernel, user space, user stack)
 */
#ifdef __x86_64__
#include <x86/pgtable_64.h>
#else
#include <x86/pgtable_32.h>
#endif

/* defined in x86/paging_*.c */
unsigned long init_kernel_mapping(unsigned long kernel_start, unsigned long kernel_end, unsigned long mem_end);

#endif