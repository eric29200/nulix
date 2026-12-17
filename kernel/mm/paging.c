#include <mm/mm.h>
#include <proc/sched.h>
#include <drivers/block/blk_dev.h>
#include <mm/paging.h>
#include <mm/highmem.h>
#include <mm/swap.h>
#include <sys/syscall.h>
#include <x86/uaccess.h>
#include <x86/interrupt.h>
#include <proc/softirq.h>
#include <stdio.h>
#include <string.h>
#include <stderr.h>

/* global pages */
unsigned long nr_pages;
struct page *page_array;

/* page directories */
pgd_t *pgd_kernel = NULL;

/*
 * Wait on a page.
 */
void wait_on_page(struct page *page)
{
	unsigned long flags;

	/* keep a reference on page while sleeping */
	get_page(page);

	while (PageLocked(page)) {
		/* execute requests */
		execute_block_requests();

		/* wait for the end of i/o */
		irq_save(flags);
		if (PageLocked(page))
			sleep_on(&page->wait);
		irq_restore(flags);
	}

	__free_page(page);
}

/*
 * Try to lock a page.
 */
int trylock_page(struct page *page)
{
	return !test_and_set_bit(&page->flags, PG_lock);
}

/*
 * Lock a page.
 */
void lock_page(struct page *page)
{
	while (!trylock_page(page))
		wait_on_page(page);
}

/*
 * Unlock a page.
 */
void unlock_page(struct page *page)
{
	clear_bit(&page->flags, PG_lock);
	wake_up(&page->wait);
}

/*
 * Wait on pages and release them.
 */
void wait_on_pages(size_t pages_count, struct page **pages)
{
	size_t i;

	for (i = 0; i < pages_count; i++) {
		wait_on_page(pages[i]);
		__free_page(pages[i]);
	}
}

/*
 * Flush a Translation Lookaside Buffer entry.
 */
void flush_tlb_page(pgd_t *pgd, unsigned long address)
{
	if (pgd == current->mm->pgd)
		__asm__ __volatile__("invlpg (%0)" :: "r" (address) : "memory");
}

/*
 * Flush Translation Lookaside Buffers.
 */
void flush_tlb(pgd_t *pgd)
{
	if (pgd == current->mm->pgd)
		switch_pgd(pgd);
}

/*
 * Allocate a new page table entry.
 */
pte_t *pte_alloc(pmd_t *pmd, unsigned long address)
{
	pte_t *pte;

	/* page table already allocated */
	if (!pmd_none(*pmd))
		goto out;

	/* create a new page table */
	pte = (pte_t *) get_free_page();
	if (!pte)
		return NULL;

	/* reset page table */
	memset(pte, 0, PAGE_SIZE);

	/* set page table */
	*pmd = __pa(pte) | PAGE_TABLE;
out:
	return pte_offset(pmd, address);
}

/*
 * Find the page middle directory entry of an address.
 */
pmd_t *find_pmd(pgd_t *pgd, unsigned long address)
{
	pud_t *pud;
	pmd_t *pmd;

	/* get page directory entry */
	pgd = pgd_offset(pgd, address);
	if (pgd_none(*pgd))
		return NULL;

	/* get page upper directory entry */
	pud = pud_offset(pgd, address);
	if (pud_none(*pud))
		return NULL;

	/* get page middle directory entry */
	pmd = pmd_offset(pud, address);
	if (pmd_none(*pmd))
		return NULL;

	return pmd;
}

/*
 * Find the page table directory entry of an address (allocate page tables if needed).
 */
pmd_t *get_pte_alloc(pgd_t *pgd, unsigned long address)
{
	pud_t *pud;
	pmd_t *pmd;

	pud = pud_alloc(pgd_offset(pgd, address), address);
	if (!pud)
		return NULL;

	pmd = pmd_alloc(pud, address);
	if (!pmd)
		return NULL;

	return pte_alloc(pmd, address);
}

/*
 * Free a page table entry.
 */
static int pte_free(pte_t pte)
{
	struct page *page;

	if (pte_none(pte))
		return 0;

	if (!pte_present(pte)) {
		swap_free(pte);
		return 0;
	}

	/* get page */
	page = pte_page(pte);
	if (!VALID_PAGE(page) || PageReserved(page))
		return 0;

	/* free page */
	free_page_and_swap_cache(page);
	return 1;
}

/*
 * Forget a page table entry.
 */
static void forget_pte(pte_t pte)
{
	pte_free(pte);
}

/*
 * Remap pages.
 */
static void remap_pte_range(pte_t *pte, unsigned long start, size_t size, unsigned long phys_addr, int pgprot)
{
	unsigned long end;
	struct page *page;
	pte_t old_page;

	/* compute end address */
	end = start + size;
	if (end > ((start + PMD_SIZE) & PMD_MASK))
		end = ((start + PMD_SIZE) & PMD_MASK);

	/* remap page table entries */
	do {
		old_page = *pte;

		/* set page table entry */
		pte_clear(pte);
		page = virt_to_page(__va(phys_addr));
		if (!VALID_PAGE(page) || PageReserved(page))
			*pte = mk_pte_phys(phys_addr, pgprot);

		/* forget old entry */
		forget_pte(old_page);

		start += PAGE_SIZE;
		phys_addr += PAGE_SIZE;
		pte++;
	} while (start < end);
}

/*
 * Remap pages.
 */
static int remap_pmd_range(pud_t *pud, unsigned long start, unsigned long end, unsigned long phys_addr, int pgprot)
{
	unsigned long next;
	pmd_t *pmd;
	pte_t *pte;

	/* allocate page middle directory */
	pmd = pmd_alloc(pud, start);
	if (!pmd)
		return -ENOMEM;

	do {
		next = pmd_addr_end(start, end);

		/* allocate page table entries */
		pte = pte_alloc(pmd, start);
		if (!pte)
			return -ENOMEM;

		/* remap */
		remap_pte_range(pte, start, next - start, phys_addr, pgprot);

		phys_addr += next - start;
		start = next;
		pmd++;
	} while (start < end);

	return 0;
}

/*
 * Remap pages.
 */
static int remap_pud_range(pgd_t *pgd, unsigned long start, unsigned long end, unsigned long phys_addr, int pgprot)
{
	unsigned long next;
	pud_t *pud;
	int ret;

	/* allocate page upper directory */
	pud = pud_alloc(pgd, start);
	if (!pud)
		return -ENOMEM;

	do {
		next = pud_addr_end(start, end);

		ret = remap_pmd_range(pud, start, next, phys_addr, pgprot);
		if (ret)
			return ret;

		phys_addr += next - start;
		start = next;
		pud++;
	} while (start < end);

	return 0;
}

/*
 * Remap pages.
 */
static int remap_pgd_range(pgd_t *pgd, unsigned long start, unsigned long end, unsigned long phys_addr, int pgprot)
{
	pgd_t *dir = pgd_offset(pgd, start);
	unsigned long next;
	int ret = 0;

	do {
		next = pgd_addr_end(start, end);

		ret = remap_pud_range(dir, start, next, phys_addr, pgprot);
		if (ret)
			break;

		phys_addr += next - start;
		start = next;
		dir++;
	} while (start < end);

	/* flush tlb */
	flush_tlb(pgd);

	return ret;
}

/*
 * Remap pages.
 */
int remap_page_range(unsigned long start, unsigned long phys_addr, size_t size, int pgprot)
{
	return remap_pgd_range(current->mm->pgd, start, start + size, phys_addr, pgprot);
}

/*
 * Map device memory in kernel address space (at IOREMAP_ADDR(phys_addr)).
 */
int ioremap(unsigned long phys_addr, size_t size, int pgprot)
{
	unsigned long start = IOREMAP_ADDR(phys_addr);

	return remap_pgd_range(pgd_kernel, start, start + size, phys_addr, pgprot);
}

/*
 * Unmap pages.
 */
static size_t zap_pte_range(pmd_t *pmd, unsigned long address, size_t size)
{
	unsigned long page_idx, end;
	size_t freed = 0;
	pte_t *pte;

	/* check page table */
	if (pmd_none(*pmd))
		return 0;

	/* compute end address */
	end = address + size;
	if (end > ((address + PMD_SIZE) & PMD_MASK))
		end = ((address + PMD_SIZE) & PMD_MASK);

	/* free page table entries */
	do {
		/* get page table entry */
		page_idx = (address >> PAGE_SHIFT) & (PTRS_PER_PTE - 1);
		pte = (pte_t *) pmd_page(*pmd) + page_idx;

		/* free page table entry */
		if (!pte_none(*pte)) {
			freed += pte_free(*pte);
			pte_clear(pte);
		}

		address += PAGE_SIZE;
	} while (address < end);

	return freed;
}

/*
 * Unmap pages.
 */
static size_t zap_pmd_range(pud_t *pud, unsigned long address, unsigned long end)
{
	unsigned long next;
	size_t freed = 0;
	pmd_t *pmd;

	/* check page middle directory */
	if (pud_none(*pud))
		return 0;

	/* free page tables */
	pmd = pmd_offset(pud, address);
	do {
		next = pmd_addr_end(address, end);
		freed += zap_pte_range(pmd, address, next - address);
		address = next;
		pmd++;
	} while (address < end);

	return freed;
}

/*
 * Unmap pages.
 */
static size_t zap_pud_range(pgd_t *pgd, unsigned long address, unsigned long end)
{
	unsigned long next;
	size_t freed = 0;
	pud_t *pud;

	/* check page upper directory */
	if (pgd_none(*pgd))
		return 0;

	/* free page middle directories */
	pud = pud_offset(pgd, address);
	do {
		next = pud_addr_end(address, end);
		freed += zap_pmd_range(pud, address, next);
		address = next;
		pud++;
	} while (address < end);

	return freed;
}

/*
 * Unmap pages.
 */
size_t zap_page_range(pgd_t *pgd, unsigned long address, size_t size)
{
	unsigned long end = address + size, next;
	size_t freed = 0;
	pgd_t *dir;

	/* get page directory */
	dir = pgd_offset(pgd, address);

	/* free page directory */
	do {
		next = pgd_addr_end(address, end);
		freed += zap_pud_range(dir, address, next);
		address = next;
		dir++;
	} while (address < end);

	/* flush tlb */
	flush_tlb(pgd);

	return freed;
}

/*
 * Change protection of present pages.
 */
void change_protection(pgd_t *pgd, unsigned long start, unsigned long end, int pgprot)
{
	unsigned long address;
	pmd_t *pmd;
	pte_t *pte;

	for (address = start; address < end;) {
		/* no page table : go to next */
		pmd = find_pmd(pgd, address);
		if (!pmd) {
			address = pmd_addr_end(address, end);
			continue;
		}

		/* change protection */
		pte = pte_offset(pmd, address);
		if (pte_present(*pte))
			*pte = pte_modify(*pte, pgprot);

		address += PAGE_SIZE;
	}

	/* flush tlb */
	flush_tlb(pgd);
}

/*
 * Anonymous page mapping.
 */
static int do_anonymous_page(struct vm_area *vma, pte_t *pte, int write_access)
{
	struct page *page;

	/* try to get a page */
	page = __get_free_page(GFP_HIGHUSER);
	if (!page)
		return 0;

	/* clear page */
	clear_user_highpage(page);

	/* make page table entry */
	*pte = mk_pte(page, vma->vm_page_prot);
	if (write_access)
		*pte = pte_mkdirty(pte_mkwrite(*pte));

	/* update memory size */
	vma->vm_mm->rss++;

	return 1;
}

/*
 * Handle a no page fault.
 */
static int do_no_page(struct vm_area *vma, unsigned long address, int write_access, pte_t *pte)
{
	struct page *page, *new_page;

	/* page align address */
	address &= PAGE_MASK;

	/* anonymous page mapping */
	if (!vma->vm_ops || !vma->vm_ops->nopage)
		return do_anonymous_page(vma, pte, write_access);

	/* specific mapping */
	new_page = vma->vm_ops->nopage(vma, address);
	if (!new_page)
		return 0;

	/* no share : copy to new page and keep old page in offset */
	if (write_access && !(vma->vm_flags & VM_SHARED)) {
		/* get a new page */
		page = __get_free_page(GFP_HIGHUSER);
		if (!page) {
			__free_page(new_page);
			return 0;
		}

		/* copy page */
		copy_user_highpage(page, new_page);

		/* release cache page */
		__free_page(new_page);
		new_page = page;
	}

	/* make page table entry */
	*pte = mk_pte(new_page, vma->vm_page_prot);
	if (write_access)
		*pte = pte_mkdirty(pte_mkwrite(*pte));

	/* update memory size */
	vma->vm_mm->rss++;

	return 1;
}

/*
 * Handle a read only page fault.
 */
static int do_wp_page(struct vm_area *vma, unsigned long address, pte_t *pte)
{
	struct page *old_page, *new_page;

	/* get page */
	old_page = pte_page(*pte);

	/* shared mapping or only one user : make page table entry writable */
	if ((vma->vm_flags & VM_SHARED) || old_page->count == 1) {
		*pte = pte_mkdirty(pte_mkwrite(*pte));
		flush_tlb_page(vma->vm_mm->pgd, address);
		return 1;
	}

	/* get a new page (keep a reference on old page, since we can sleep) */
	get_page(old_page);
	new_page = __get_free_page(GFP_HIGHUSER);
	if (!new_page) {
		__free_page(old_page);
		return 0;
	}

	/* old page was swapped out while we slept : retry */
	if (!pte_present(*pte) || pte_page(*pte) != old_page) {
		__free_page(new_page);
		__free_page(old_page);
		return 1;
	}

	/* copy page */
	copy_user_highpage(new_page, old_page);

	/* set pte */
	*pte = pte_mkdirty(pte_mkwrite(mk_pte(new_page, vma->vm_page_prot)));
	flush_tlb_page(vma->vm_mm->pgd, address);

	/* free old page (our reference, and the one of the page table) */
	__free_page(old_page);
	__free_page(old_page);

	return 1;
}

/*
 * Expand stack.
 */
static int expand_stack(struct vm_area *vma, unsigned long addr)
{
	/* page align address */
	addr &= PAGE_MASK;

	/* check stack limit */
	if (vma->vm_end - addr > USTACK_LIMIT)
		return -ENOMEM;

	/* grow stack */
	vma->vm_start = addr;

	return 0;
}

/*
 * Handle memory fault.
 */
static int handle_pte_fault(struct vm_area *vma, unsigned long address, int write_access, pte_t *pte)
{
	/* page not present */
	if (!pte_present(*pte)) {
		if (pte_none(*pte))
			return do_no_page(vma, address, write_access, pte);
		return swap_in(vma, pte, *pte, write_access);
	}

	/* write access */
	if (write_access)
		return do_wp_page(vma, address, pte);

	return 1;
}

/*
 * Handle memory fault.
 */
static int handle_mm_fault(struct vm_area *vma, unsigned long address, int write_access)
{
	pte_t *pte;

	/* get page table entry */
	pte = get_pte_alloc(vma->vm_mm->pgd, address);
	if (!pte)
		return -1;

	/* handle fault */
	return handle_pte_fault(vma, address, write_access, pte);
}

/*
 * Read the memory of a process (return number of bytes read).
 */
size_t read_process_memory(struct mm_struct *mm, unsigned long addr, void *buf, size_t len)
{
	struct vm_area *vma;
	struct page *page;
	size_t n, done;
	pmd_t *pmd;
	pte_t *pte;

	down(&mm->mmap_sem);

	for (done = 0; done < len; done += n, addr += n) {
		/* get memory region */
		vma = find_vma(mm, addr);
		if (!vma || vma->vm_start > addr || !(vma->vm_flags & (VM_READ | VM_EXEC)))
			break;

		/* load page (it can be swapped out as soon as we sleep) */
		for (;;) {
			pmd = find_pmd(mm->pgd, addr);
			if (pmd) {
				pte = pte_offset(pmd, addr);
				if (pte_present(*pte))
					break;
			}

			if (handle_mm_fault(vma, addr, 0) <= 0)
				goto out;
		}

		/* not a memory page */
		page = pte_page(*pte);
		if (!VALID_PAGE(page))
			break;

		/* copy data */
		n = PAGE_SIZE - (addr & ~PAGE_MASK);
		if (n > len - done)
			n = len - done;
		get_page(page);
		memcpy(buf + done, kmap(page) + (addr & ~PAGE_MASK), n);
		kunmap(page);
		__free_page(page);
	}
out:
	up(&mm->mmap_sem);
	return done;
}

/*
 * Page fault handler.
 */
void page_fault_handler(struct registers *regs)
{
	int present, write_access, user, reserved, id, ret;
	struct mm_struct *mm = current->mm;
	unsigned long fault_addr;
	struct vm_area *vma;

	/* faulting address is stored in CR2 register */
	__asm__ volatile("mov %%cr2, %0" : "=r" (fault_addr));

	/* CR2 is saved : handle the fault with interrupts enabled, if the faulting code had them enabled */
	if (regs->flags & EFLAGS_IF)
		irq_enable();

	/* page fault on task end : kill current task */
	if (fault_addr == TASK_RETURN_ADDRESS) {
		do_exit(0);
		return;
	}

	/* get fault informations */
	present = regs->err_code & 0x1 ? 1 : 0;
	write_access = regs->err_code & 0x2 ? 1 : 0;
	user = regs->err_code & 0x4 ? 1 : 0;
	reserved = regs->err_code & 0x8 ? 1 : 0;
	id = regs->err_code & 0x10 ? 1 : 0;

	/* kernel bug : don't try to lock memory map */
	if (!mm || in_interrupt() || (!user && !user_range_ok(fault_addr, 1)))
		goto bad_area_nolock;

	/* lock memory map : other tasks can share it, and we can sleep */
	down(&mm->mmap_sem);

	/* get memory region */
	vma = find_vma(mm, fault_addr);
	if (!vma)
		goto bad_area;

	/* good area */
	if (vma->vm_start <= fault_addr)
		goto good_area;

	/* maybe stack needs to be grown ? */
	if (vma->vm_flags & VM_GROWSDOWN)
		goto expand_stack;

	/* else bad page fault */
	goto bad_area;
expand_stack:
	if (expand_stack(vma, fault_addr))
		goto bad_area;
	up(&mm->mmap_sem);
	return;
good_area:
	/* write violation */
	if (write_access && !(vma->vm_flags & VM_WRITE))
		goto bad_area;

	/* read violation (page is present but protected) */
	if (!write_access && (present || !(vma->vm_flags & (VM_READ | VM_WRITE | VM_EXEC))))
		goto bad_area;

	/* handle fault */
	ret = handle_mm_fault(vma, fault_addr, write_access);
	if (ret <= 0)
		goto bad_area;

	up(&mm->mmap_sem);
	return;
bad_area:
	up(&mm->mmap_sem);
bad_area_nolock:
	/* fault in a user copy : make it fail (caller may hold locks, don't kill it) */
	if (!user && regs->ip >= (unsigned long) __copy_user
		&& regs->ip < (unsigned long) __copy_user_fault
		&& user_range_ok(fault_addr, 1)) {
		regs->ip = (unsigned long) __copy_user_fault;
		return;
	}

	/* output message */
	printk("Page fault at address=0x%lx | present=%d write-access=%d user-mode=%d reserved=%d instruction-fetch=%d (process %d - %s at 0x%lx)\n",
		fault_addr, present, write_access, user, reserved, id, current->pid, current->name, regs->ip);

	/* user mode : exit process */
	if (user)
		do_exit(SIGKILL);

	/* fault on a user address */
	if (user_range_ok(fault_addr, 1) && current->pid > 1) {
		printk("Process %d (%s) : bad pointer 0x%lx given to system call %d, killed\n",
			current->pid, current->name, fault_addr, (int) current->thread.regs.orig_ax);
		do_exit(SIGSEGV);
	}

	/* otherwise panic */
	panic("");
}

/*
 * Switch page directory.
 */
void switch_pgd(pgd_t *pgd)
{
	unsigned long cr0;

	/* switch */
	__asm__ volatile("mov %0, %%cr3" :: "r" (__pa(pgd)));
	__asm__ volatile("mov %%cr0, %0" : "=r" (cr0));

	/* enable paging */
	cr0 |= CR0_PG | CR0_WP;
	__asm__ volatile("mov %0, %%cr0" :: "r" (cr0));
}

/*
 * Create a new page directory.
 */
pgd_t *create_page_directory()
{
	pgd_t *pgd_new;

	/* create a new page directory */
	pgd_new = (pgd_t *) get_free_page();
	if (!pgd_new)
		return NULL;

	/* copy kernel page directory */
	memcpy(pgd_new, pgd_kernel, PAGE_SIZE);

	return pgd_new;
}

/*
 * Copy a page table entry.
 */
static void copy_one_pte(pte_t *pte_src, pte_t *pte_dst, struct vm_area *vma)
{
	pte_t pte = *pte_src;
	struct page *page;

	/* skip empty */
	if (pte_none(pte))
		return;

	/* swapped page : duplicate swap entry */
	if (!pte_present(pte)) {
		swap_duplicate(pte);
		*pte_dst = pte;
		return;
	}

	/* virtual page */
	page = pte_page(pte);
	if (!VALID_PAGE(page) || PageReserved(page)) {
		*pte_dst = pte;
		return;
	}

	/* copy on write : write protect it both in src and dst */
	if ((vma->vm_flags & (VM_SHARED | VM_WRITE)) == VM_WRITE) {
		pte = pte_wrprotect(pte);
		*pte_src = pte;
	}

	/* shared mapping : mark it clean in dst */
	if (vma->vm_flags & VM_SHARED)
		pte = pte_mkclean(pte);

	/* set pte */
	*pte_dst = pte_mkold(pte);

	/* update page reference count */
	page->count++;
}

/*
 * Copy page range.
 */
static int copy_pte_range(pmd_t *pmd_src, pmd_t *pmd_dst, struct vm_area *vma, unsigned long address, unsigned long end)
{
	pte_t *pte_src, *pte_dst;

	/* no page table */
	if (pmd_none(*pmd_src))
		return 0;

	/* allocate a new page table */
	pte_dst = pte_alloc(pmd_dst, address);
	if (!pte_dst)
		return -ENOMEM;

	/* copy each page table entry */
	pte_src = pte_offset(pmd_src, address);
	for (; address < end; address += PAGE_SIZE)
		copy_one_pte(pte_src++, pte_dst++, vma);

	return 0;
}

/*
 * Copy page range.
 */
static int copy_pmd_range(pud_t *pud_src, pud_t *pud_dst, struct vm_area *vma, unsigned long address, unsigned long end)
{
	pmd_t *pmd_src, *pmd_dst;
	unsigned long next;

	/* no page middle directory */
	if (pud_none(*pud_src))
		return 0;

	/* allocate a new page middle directory */
	pmd_dst = pmd_alloc(pud_dst, address);
	if (!pmd_dst)
		return -ENOMEM;

	/* copy each page table */
	pmd_src = pmd_offset(pud_src, address);
	for (; address < end; address = next) {
		next = pmd_addr_end(address, end);
		if (copy_pte_range(pmd_src++, pmd_dst++, vma, address, next))
			return -ENOMEM;
	}

	return 0;
}

/*
 * Copy page range.
 */
static int copy_pud_range(pgd_t *pgd_src, pgd_t *pgd_dst, struct vm_area *vma, unsigned long address, unsigned long end)
{
	pud_t *pud_src, *pud_dst;
	unsigned long next;

	/* no page upper directory */
	if (pgd_none(*pgd_src))
		return 0;

	/* allocate a new page upper directory */
	pud_dst = pud_alloc(pgd_dst, address);
	if (!pud_dst)
		return -ENOMEM;

	/* copy each page middle directory */
	pud_src = pud_offset(pgd_src, address);
	for (; address < end; address = next) {
		next = pud_addr_end(address, end);
		if (copy_pmd_range(pud_src++, pud_dst++, vma, address, next))
			return -ENOMEM;
	}

	return 0;
}

/*
 * Copy page range.
 */
int copy_page_range(pgd_t *pgd_src, pgd_t *pgd_dst, struct vm_area *vma)
{
	unsigned long address = vma->vm_start, end = vma->vm_end, next;

	/* get page directories */
	pgd_src = pgd_offset(pgd_src, address);
	pgd_dst = pgd_offset(pgd_dst, address);

	/* copy each page upper directory */
	for (; address < end; address = next) {
		next = pgd_addr_end(address, end);
		if (copy_pud_range(pgd_src++, pgd_dst++, vma, address, next))
			return -ENOMEM;

	}

	return 0;
}

/*
 * Free a page table.
 */
static void free_pte_table(pmd_t *pmd)
{
	struct page *page;
	pte_t *ptes;
	int i;

	/* no page table */
	if (pmd_none(*pmd))
 		return;

	/* free pages */
	ptes = pte_offset(pmd, 0UL);
	for (i = 0; i < PTRS_PER_PTE; i++) {
		if (pte_none(ptes[i]))
			continue;

		page = pte_page(ptes[i]);
		if (VALID_PAGE(page))
			__free_page(page);
	}

	/* free page table */
	free_page(ptes);
}

/*
 * Free a page middle directory.
 */
static void free_pmd_table(pud_t *pud)
{
	pmd_t *pmd;
	int i;

	/* no page middle directory */
	if (pud_none(*pud))
		return;

	/* free page tables */
	pmd = pmd_offset(pud, 0UL);
	for (i = 0; i < PTRS_PER_PMD; i++)
		free_pte_table(&pmd[i]);

	/* free page middle directory */
	pmd_free(pmd);
}

/*
 * Free a page upper directory.
 */
static void free_pud_table(pgd_t *pgd)
{
	pud_t *pud;
	int i;

	/* no page upper directory */
	if (pgd_none(*pgd))
		return;

	/* free page middle directories */
	pud = pud_offset(pgd, 0UL);
	for (i = 0; i < PTRS_PER_PUD; i++)
		free_pmd_table(&pud[i]);

	/* free page upper directory */
	pud_free(pud);
}

/*
 * Free a page directory.
 */
void free_pgd(pgd_t *pgd)
{
	int i;

	if (!pgd)
		return;

	/* free page tables (except kernel ones) */
	for (i = 0; i < PTRS_PER_PGD; i++)
		if ((pgd[i] & PAGE_MASK) != (pgd_kernel[i] & PAGE_MASK))
			free_pud_table(&pgd[i]);

	/* free page directory */
	free_page(pgd);
}

/*
 * Init paging.
 */
int init_paging(unsigned long kernel_start, unsigned long kernel_end, unsigned long mem_end)
{
	int ret;

	/* compute number of pages */
	nr_pages = mem_end / PAGE_SIZE;

	/* create kernel page tables */
	kernel_end = init_kernel_mapping(kernel_start, kernel_end, mem_end);

	/* register page fault handler */
	register_exception_handler(14, page_fault_handler);

	/* enable paging */
	switch_pgd(pgd_kernel);

	/* init page allocation */
	ret = init_page_alloc(kernel_start, kernel_end);
	if (ret)
		return ret;

	/* init page cache */
	init_page_cache();

	return 0;
}
