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
 *   - HIGHMEM_MAPPED : is high memory always mapped in kernel space ?
 */
#include <asm/pgtable_arch.h>

#define PAGE_PRESENT			0x001
#define PAGE_RW				0x002
#define PAGE_USER			0x004
#define PAGE_PCD			0x010
#define PAGE_ACCESSED			0x020
#define PAGE_DIRTY			0x040
#define PAGE_PROTNONE			0x080

#define PAGE_NONE			(PAGE_PRESENT | PAGE_ACCESSED)
#define PAGE_SHARED			(PAGE_PRESENT | PAGE_RW | PAGE_USER | PAGE_ACCESSED)
#define PAGE_COPY			(PAGE_PRESENT | PAGE_USER | PAGE_ACCESSED)
#define PAGE_READONLY			(PAGE_PRESENT | PAGE_USER | PAGE_ACCESSED)
#define PAGE_KERNEL			(PAGE_PRESENT | PAGE_RW | PAGE_DIRTY | PAGE_ACCESSED)
#define PAGE_KERNEL_READONLY		(PAGE_PRESENT | PAGE_ACCESSED)
#define PAGE_TABLE			(PAGE_PRESENT | PAGE_RW | PAGE_USER | PAGE_ACCESSED | PAGE_DIRTY)

/* entry of a swapped page (not present) */
#define SWP_TYPE(entry)			(((entry) >> 1) & 0x3F)
#define SWP_OFFSET(entry)		((entry) >> 8)
#define SWP_ENTRY(type, offset)		(((type) << 1) | ((offset) << 8))

#define pmd_none(pmd)			(!(pmd))
#define pte_prot(pte)			((pte) & (PAGE_SIZE - 1))
#define pte_dirty(pte)			((pte) & PAGE_DIRTY)
#define pte_present(pte)		((pte) & (PAGE_PRESENT | PAGE_PROTNONE))

/* do 2 page directory entries map the same table ? (accessed bit is set by the processor) */
#define pgd_same(a, b)			(((a) & PAGE_MASK) == ((b) & PAGE_MASK))

static inline pte_t pte_mkwrite(pte_t pte)
{
	pte |= PAGE_RW;
	return pte;
}

static inline pte_t pte_wrprotect(pte_t pte)
{
	pte &= ~PAGE_RW;
	return pte;
}

static inline pte_t pte_mkdirty(pte_t pte)
{
	pte |= PAGE_DIRTY;
	return pte;
}

static inline pte_t pte_mkclean(pte_t pte)
{
	pte &= ~PAGE_DIRTY;
	return pte;
}

static inline pte_t pte_mkold(pte_t pte)
{
	pte &= ~PAGE_ACCESSED;
	return pte;
}

static inline pte_t pte_modify(pte_t pte, unsigned long prot)
{
	return (pte & (PAGE_MASK | PAGE_PCD | PAGE_ACCESSED | PAGE_DIRTY)) | prot;
}

/*
 * Get page table address.
 */
static inline unsigned long pmd_page(pmd_t pmd)
{
	return (unsigned long) __va(pmd & PAGE_MASK);
}

/*
 * Set the page table of a page middle directory entry.
 */
static inline void pmd_populate(pmd_t *pmd, pte_t *pte)
{
	*pmd = __pa(pte) | PAGE_TABLE;
}

/*
 * Flush the Translation Lookaside Buffer entry of an address, in current address space.
 */
static inline void __flush_tlb_page(unsigned long address)
{
	__asm__ __volatile__("invlpg (%0)" :: "r" (address) : "memory");
}

#endif
