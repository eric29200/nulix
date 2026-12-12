#include <x86/interrupt.h>
#include <x86/io.h>
#include <sys/syscall.h>
#include <proc/sched.h>
#include <proc/softirq.h>
#include <kernel_stat.h>
#include <stdio.h>

/*
 * x86 cpu exceptions messages
 */
static const char *exception_messages[] = {
	"Division By Zero Exception",
	"Debug Exception",
	"Non Maskable Interrupt Exception",
	"Breakpoint Exception",
	"Into Detected Overflow Exception",
	"Out of Bounds Exception",
	"Invalid Opcode Exception",
	"No Coprocessor Exception",
	"Double Fault Exception",
	"Coprocessor Segment Overrun Exception",
	"Bad TSS Exception",
	"Segment Not Present Exception",
	"Stack Fault Exception",
	"General Protection Fault Exception",
	"Page Fault Exception",
	"Unknown Interrupt Exception",
	"Coprocessor Fault Exception",
	"Alignment Check Exception (486+)",
	"Machine Check Exception (Pentium/586+)",
	"SIMD Floating-Point Exception"
};

/* exception handlers */
typedef void (*handler_t)(struct registers *);
static handler_t exception_handlers[NR_EXCEPTIONS] = { 0 };

/*
 * Register an exception handler.
 */
void register_exception_handler(uint32_t n, void *handler)
{
	exception_handlers[n] = handler;
}

/*
 * Exception handler.
 */
void exception_handler(struct registers *regs)
{
	/* exception from user mode : this is not a system call */
	if ((regs->cs & 3) == 3 && regs->int_no != 0x80)
		regs->orig_eax = -1;

	/* handle exception */
	if (exception_handlers[regs->int_no]) {
		exception_handlers[regs->int_no](regs);
		goto out;
	}

	/* print exception and exit */
	printk("[Interrupt] code=%d, message=%s (process %d - %s @ 0x%x)\n",
		regs->int_no,
		regs->int_no < 20 ? exception_messages[regs->int_no]: "",
		current->pid,
		current->name,
		regs->eip);
	do_exit(SIGSEGV);

out:
	/* return path (signals and reschedule checks) runs with interrupts disabled */
	irq_disable();

	/* run bottom halves (only if the faulting code had interrupts enabled) */
	if ((regs->eflags & EFLAGS_IF) && bh_pending())
		do_bottom_half();
}
