#include <asm/interrupt.h>
#include <mm/paging.h>
#include <proc/sched.h>

#define CR0_WP				0x00010000		/* write protect */
#define CR0_PG				0x80000000		/* paging */

/* page fault error code has the same bits as page fault flags */
_Static_assert(FAULT_PRESENT == 0x01 && FAULT_WRITE == 0x02 && FAULT_USER == 0x04 && FAULT_RESERVED == 0x08 && FAULT_EXEC == 0x10,
	       "fix page fault flags");
#define FAULT_MASK			0x1F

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
 * Page fault handler.
 */
void page_fault_handler(struct registers *regs)
{
	unsigned long fault_addr;

	/* faulting address is stored in CR2 register */
	__asm__ volatile("mov %%cr2, %0" : "=r" (fault_addr));

	/* CR2 is saved : handle the fault with interrupts enabled, if the faulting code had them enabled */
	if (interrupts_enabled(regs))
		irq_enable();

	do_page_fault(regs, fault_addr, regs->err_code & FAULT_MASK);
}
