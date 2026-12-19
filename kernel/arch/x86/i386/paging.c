#include <mm/paging.h>
#include <mm/highmem.h>
#include <string.h>

/* end of kernel code */
extern char kernel_text_end[];

/*
 * Create kernel page tables (after kernel code), and return the new end of the kernel.
 * Paging is not enabled yet : physical addresses are used.
 */
unsigned long init_kernel_mapping(unsigned long kernel_start, unsigned long kernel_end, unsigned long mem_end)
{
	unsigned long addr, i;
	pgd_t *pgd;
	pmd_t *pmd;
	pte_t *pte;

	/* allocate kernel page directory after kernel code */
	pgd_kernel = (pgd_t *) PAGE_ALIGN_UP(kernel_end);
	memset(pgd_kernel, 0, PAGE_SIZE);
	kernel_end = (unsigned long) pgd_kernel + PAGE_SIZE;

	/*
	 * Map kernel code pages to low memory :
	 *   - kernel code is read only
	 *   - everything else (kernel data, bss, boot page tables, bios area) is read/write
	 */
	pmd = (pmd_t *) pgd_kernel;
	for (addr = KCODE_START; addr < KCODE_END; ) {
		/* allocate page table */
		*pmd = (pmd_t) kernel_end | PAGE_TABLE;
		kernel_end += PAGE_SIZE;

		/* set page table entries */
		for (i = 0; i < PTRS_PER_PTE; i++) {
			pte = (pte_t *) (*pmd & PAGE_MASK) + i;
			if (addr >= kernel_start && addr < (unsigned long) kernel_text_end)
				*pte = mk_pte_phys(addr, PAGE_KERNEL_READONLY);
			else
				*pte = mk_pte_phys(addr, PAGE_KERNEL);
			addr += PAGE_SIZE;
		}

		/* go to next page table */
		pmd++;
	}

	/* map kernel pages to high memory */
	pmd = (pmd_t *) pgd_kernel + 768;
	for (addr = 0; addr < mem_end && addr < __pa(KPAGE_END);) {
		/* allocate page table */
		*pmd = (pmd_t) kernel_end | PAGE_TABLE;
		kernel_end += PAGE_SIZE;

		/* set page table entries */
		for (i = 0; i < PTRS_PER_PTE; i++) {
			pte = (pte_t *) (*pmd & PAGE_MASK) + i;

			if (addr < mem_end && addr < __pa(KPAGE_END))
				*pte = mk_pte_phys(addr, PAGE_KERNEL);
			else
				*pte = 0;

			addr += PAGE_SIZE;
		}

		/* go to next page table */
		pmd++;
	}

	/* allocate pkmap page table entries */
	addr = PKMAP_BASE;
	pgd = pgd_offset(pgd_kernel, addr);
	pmd = pmd_offset(pud_offset(pgd, addr), addr);
	*pmd = (pmd_t) kernel_end | PAGE_TABLE;
	kernel_end += PAGE_SIZE;
	pkmap_page_table = pte_offset(pmd, addr);

	/* from now on, use page directory through high memory */
	pgd_kernel = __va(pgd_kernel);

	return kernel_end;
}
