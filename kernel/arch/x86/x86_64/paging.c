#include <mm/paging.h>
#include <mm/highmem.h>
#include <string.h>

/* end of kernel code */
extern char kernel_text_end[];

/* end of used memory (only used to create kernel page tables) */
static unsigned long early_end;

/*
 * Allocate a directory or a page table, if needed.
 */
static int table_alloc(unsigned long *entry)
{
	void *table;

	/* already allocated */
	if (*entry)
		return 0;

	/* create a new table */
	table = get_free_page();
	if (!table)
		return -1;

	/* set entry */
	memset(table, 0, PAGE_SIZE);
	*entry = __pa(table) | PAGE_TABLE;

	return 0;
}

/*
 * Allocate a new page upper directory.
 */
pud_t *pud_alloc(pgd_t *pgd, unsigned long address)
{
	if (table_alloc(pgd))
		return NULL;

	return pud_offset(pgd, address);
}

/*
 * Allocate a new page middle directory.
 */
pmd_t *pmd_alloc(pud_t *pud, unsigned long address)
{
	if (table_alloc(pud))
		return NULL;

	return pmd_offset(pud, address);
}

/*
 * Allocate a page after the kernel (page allocator is not available yet).
 */
static unsigned long early_alloc_page()
{
	unsigned long page = early_end;

	memset(__va(page), 0, PAGE_SIZE);
	early_end += PAGE_SIZE;

	return page;
}

/*
 * Map a page in kernel page directory.
 */
static void early_map_page(unsigned long address, unsigned long phys_addr, int pgprot)
{
	pgd_t *pgd;
	pud_t *pud;
	pmd_t *pmd;

	/* get page upper directory */
	pgd = pgd_offset(pgd_kernel, address);
	if (pgd_none(*pgd))
		*pgd = early_alloc_page() | PAGE_TABLE;

	/* get page middle directory */
	pud = pud_offset(pgd, address);
	if (pud_none(*pud))
		*pud = early_alloc_page() | PAGE_TABLE;

	/* get page table */
	pmd = pmd_offset(pud, address);
	if (pmd_none(*pmd))
		*pmd = early_alloc_page() | PAGE_TABLE;

	/* map page */
	*pte_offset(pmd, address) = mk_pte_phys(phys_addr, pgprot);
}

/*
 * Create kernel page tables (after kernel code), and return the new end of the kernel.
 * Boot page tables (see arch/x86/x86_64/boot.S) are still used : they already map the first 4 GB at PAGE_OFFSET.
 */
unsigned long init_kernel_mapping(unsigned long kernel_start, unsigned long kernel_end, unsigned long mem_end)
{
	unsigned long addr;

	/* allocate kernel page directory */
	early_end = PAGE_ALIGN_UP(kernel_end);
	pgd_kernel = __va(early_alloc_page());

	/* map kernel : code is read only, everything else is read/write */
	for (addr = 0; addr < kernel_end; addr += PAGE_SIZE) {
		if (addr >= kernel_start && addr < __pa_symbol(kernel_text_end))
			early_map_page(KERNEL_BASE + addr, addr, PAGE_KERNEL_READONLY);
		else
			early_map_page(KERNEL_BASE + addr, addr, PAGE_KERNEL);
	}

	/* map all physical memory */
	for (addr = 0; addr < mem_end; addr += PAGE_SIZE)
		early_map_page(PAGE_OFFSET + addr, addr, PAGE_KERNEL);

	return early_end;
}
