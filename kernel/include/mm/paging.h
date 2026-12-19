#ifndef _MM_PAGING_H_
#define _MM_PAGING_H_

#include <asm/interrupt.h>
#include <asm/pgtable.h>
#include <proc/wait.h>
#include <mm/mm.h>
#include <lib/list.h>
#include <stddef.h>

#define PAGE_ALIGNED(addr)		(((addr) & PAGE_MASK) == (addr))
#define PAGE_ALIGN_DOWN(addr)		((addr) & PAGE_MASK)
#define PAGE_ALIGN_UP(addr)		(((addr) + PAGE_SIZE - 1) & PAGE_MASK)
#define ALIGN_UP(addr, size)		(((addr) + size - 1) & (~(size - 1)))
#define PGDIR_SIZE			(1UL << PGDIR_SHIFT)
#define PGDIR_MASK			(~(PGDIR_SIZE - 1))
#define PUD_SIZE			(1UL << PUD_SHIFT)
#define PUD_MASK			(~(PUD_SIZE - 1))
#define PMD_SIZE			(1UL << PMD_SHIFT)
#define PMD_MASK			(~(PMD_SIZE - 1))

#define CR0_WP				0x00010000		/* write protect */
#define CR0_PG				0x80000000		/* paging */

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

#define __P000				PAGE_NONE
#define __P001				PAGE_READONLY
#define __P010				PAGE_COPY
#define __P011				PAGE_COPY
#define __P100				PAGE_READONLY
#define __P101				PAGE_READONLY
#define __P110				PAGE_COPY
#define __P111				PAGE_COPY
#define __S000				PAGE_NONE
#define __S001				PAGE_READONLY
#define __S010				PAGE_SHARED
#define __S011				PAGE_SHARED
#define __S100				PAGE_READONLY
#define __S101				PAGE_READONLY
#define __S110				PAGE_SHARED
#define __S111				PAGE_SHARED

#define GFP_KERNEL			0
#define GFP_HIGHUSER			1
#define NR_ZONES			2

#define PG_uptodate			0
#define PG_lock				1
#define PG_reserved			2
#define PG_swap_cache			10

#define PageReserved(page)		test_bit(&(page)->flags, PG_reserved)
#define PageUptodate(page)		test_bit(&(page)->flags, PG_uptodate)
#define ClearPageUptodate(page)		clear_bit(&(page)->flags, PG_uptodate)
#define SetPageUptodate(page)		set_bit(&(page)->flags, PG_uptodate)
#define PageLocked(page)		test_bit(&(page)->flags, PG_lock)
#define PageSwapCache(page)		test_bit(&(page)->flags, PG_swap_cache)
#define SetPageSwapCache(page)		set_bit(&(page)->flags, PG_swap_cache)
#define ClearPageSwapCache(page)	clear_bit(&(page)->flags, PG_swap_cache)

#define page_address(page)		((page)->virtual ? (page)->virtual : __va(((page) - page_array) * PAGE_SIZE))
#define MAP_NR(addr)			(__pa(addr) >> PAGE_SHIFT)
#define VALID_PAGE(page)		((unsigned long) (page - page_array) < nr_pages)
#define virt_to_page(addr)		(&page_array[MAP_NR(addr)])
#define page_to_phys(page)		(((unsigned long) ((page) - page_array)) << PAGE_SHIFT)
#define offset_in_page(addr)		((unsigned long) (addr) & ~PAGE_MASK)

#define __mk_pte(page_nr, prot)		(((page_nr) << PAGE_SHIFT) | (prot))
#define mk_pte(page, prot)		__mk_pte((page) - page_array, (prot))
#define mk_pte_phys(phys, prot)		__mk_pte((phys) >> PAGE_SHIFT, prot)
#define pmd_none(pmd)			(!(pmd))
#define pte_page(pte)			(page_array + ((unsigned long)(((pte) >> PAGE_SHIFT))))
#define pte_prot(pte)			((pte) & (PAGE_SIZE - 1))
#define pte_clear(pte)			(*(pte) = 0)
#define pte_none(pte)			(!(pte))
#define pte_dirty(pte)			((pte) & PAGE_DIRTY)
#define pte_present(pte)		((pte) & (PAGE_PRESENT | PAGE_PROTNONE))
#define pte_index(addr)			(((addr) >> PAGE_SHIFT) & (PTRS_PER_PTE - 1))
#define pte_offset(pmd, addr)		((pte_t *) pmd_page(*(pmd)) + pte_index(addr))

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

/* page allocation */
#define __get_free_page(priority)	__get_free_pages(priority, 0)
#define __free_page(page)		__free_pages(page, 0)
#define get_free_page()			get_free_pages(0)
#define free_page(addr)			free_pages(addr, 0)
#define get_page(page)			((page)->count++)

/* defined in paging.c */
extern unsigned long nr_pages;
extern struct page *page_array;
extern pgd_t *pgd_kernel;
extern unsigned long totalram_pages;
extern unsigned long page_cache_size;

/*
 * Page structure.
 */
struct page {
	int 			count;					/* reference count */
	uint8_t			priority;				/* priority : GFP_KERNEL or GFP_USER */
	struct inode *		inode;					/* inode */
	off_t			offset;					/* offset in inode */
	uint32_t		flags;					/* flags */
	struct buffer_head *	buffers;				/* buffers of this page */
	void *			virtual;				/* virtual address (used to map high pages in kernel space) */
	void *			private;				/* used for page allocation */
	struct list_head	list;					/* next page */
	struct page *		next_hash;				/* next page in hash table */
	struct page *		prev_hash;				/* previous page in hash table */
	struct wait_queue_head	wait;					/* tassks waiting for this page */
};

/* paging */
int init_paging(unsigned long kernel_start, unsigned long kernel_end, unsigned long mem_end);
size_t zap_page_range(pgd_t *pgd, unsigned long start_address, size_t size);
void change_protection(pgd_t *pgd, unsigned long start, unsigned long end, int pgprot);
int copy_page_range(pgd_t *pgd_src, pgd_t *pgd_dst, struct vm_area *vma);
int remap_page_range(unsigned long start, unsigned long phys_addr, size_t size, int pgprot);
int ioremap(unsigned long phys_addr, size_t size, int pgprot);
void switch_pgd(pgd_t *pgd);
void page_fault_handler(struct registers *regs);
pgd_t *create_page_directory();
void free_pgd(pgd_t *pgd);
void flush_tlb_page(pgd_t *pgd, unsigned long address);
void flush_tlb(pgd_t *pgd);
size_t read_process_memory(struct mm_struct *mm, unsigned long addr, void *buf, size_t len);
void wait_on_page(struct page *page);
int trylock_page(struct page *page);
void lock_page(struct page *page);
void unlock_page(struct page *page);
void wait_on_pages(size_t pages_count, struct page **pages);
pte_t *pte_alloc(pmd_t *pmd, unsigned long address);
pmd_t *find_pmd(pgd_t *pgd, unsigned long address);
pte_t *get_pte_alloc(pgd_t *pgd, unsigned long address);

/* page allocation */
int init_page_alloc(unsigned long kernel_start, unsigned long kernel_end);
unsigned long nr_free_pages();
struct page *__get_free_pages(int priority, unsigned long order);
void __free_pages(struct page *page, unsigned long order);
void *get_free_pages(unsigned long order);
void free_pages(void *address, unsigned long order);
unsigned long get_order(size_t size);

/* page cache */
void init_page_cache();
struct page *find_page(struct inode *inode, off_t offset);
void add_to_page_cache(struct page *page, struct inode *inode, off_t offset);
void remove_from_page_cache(struct page *page);
void invalidate_inode_pages(struct inode *inode);
void truncate_inode_pages(struct inode *inode, off_t start);
int shrink_mmap(int priority, int zone);
struct page *read_cache_page(struct inode *inode, off_t offset);

/*
 * Get page directory offset for an address.
 */
static inline pgd_t *pgd_offset(pgd_t *pgd, unsigned long address)
{
	return pgd + pgd_index(address);
}

/*
 * Get the end of the range covered by a page directory entry, limited to end.
 */
static inline unsigned long pgd_addr_end(unsigned long address, unsigned long end)
{
	unsigned long next = (address + PGDIR_SIZE) & PGDIR_MASK;
	return next - 1 < end - 1 ? next : end;
}

/*
 * Get the end of the range covered by a page upper directory entry, limited to end.
 */
static inline unsigned long pud_addr_end(unsigned long address, unsigned long end)
{
	unsigned long next = (address + PUD_SIZE) & PUD_MASK;
	return next - 1 < end - 1 ? next : end;
}

/*
 * Get the end of the range covered by a page middle directory entry, limited to end.
 */
static inline unsigned long pmd_addr_end(unsigned long address, unsigned long end)
{
	unsigned long next = (address + PMD_SIZE) & PMD_MASK;
	return next - 1 < end - 1 ? next : end;
}

/*
 * Get page table address.
 */
static inline unsigned long pmd_page(pmd_t pmd)
{
	return (unsigned long) __va(pmd & PAGE_MASK);
}

#endif
