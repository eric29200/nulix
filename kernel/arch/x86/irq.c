#include <asm/interrupt.h>
#include <kernel_stat.h>
#include <asm/io.h>
#include <asm/idt.h>
#include <sys/syscall.h>
#include <proc/sched.h>
#include <proc/softirq.h>
#include <kernel_stat.h>
#include <stderr.h>
#include <stdio.h>

/* IRQ descriptors */
irq_desc_t irq_desc[NR_IRQS] = { NULL, };

/*
 * Request an IRQ.
 */
int request_irq(uint32_t irq, void *handler, uint32_t flags, const char *devname, void *dev_id)
{
	struct irq_action *action, *old;
	unsigned long iflags;

	/* check irq */
	if (irq >= NR_IRQS)
		return -EINVAL;

	/* check handler */
	if (!handler)
		return -EINVAL;

	/* allocate a new irq action */
	action = (struct irq_action *) kmalloc(sizeof(struct irq_action));
	if (!action)
		return -ENOMEM;

	/* set action */
	action->handler = handler;
	action->flags = flags;
	action->name = devname;
	action->dev_id = dev_id;
	action->next = NULL;

	/* disable interrupts */
	irq_save(iflags);

	/* install IRQ */
	old = irq_desc[irq].action;
	if (!old) {
		irq_desc[irq].action = action;
		irq_restore(iflags);
		return 0;
	}

	/* can't share irq */
	if (!(old->flags & action->flags & SA_SHIRQ)) {
		irq_restore(iflags);
		kfree(action);
		return -EBUSY;
	}

	/* install shared IRQ */
	for (; old->next; old = old->next);
	old->next = action;

	/* restore interrupts */
	irq_restore(iflags);

	return 0;
}

/*
 * Free an IRQ.
 */
void free_irq(uint32_t irq, void *dev_id)
{
	struct irq_action *action, **p;
	unsigned long flags;

	/* check irq */
	if (irq >= NR_IRQS)
		return;

	/* disable interrupts */
	irq_save(flags);

	/* find irq to free */
	for (p = &irq_desc[irq].action; (action = *p) != NULL;) {
		if (action->dev_id != dev_id) {
			p = &action->next;
			continue;
		}

		*p = action->next;
		kfree(action);
	}

	/* restore interrupts */
	irq_restore(flags);
}

/*
 * IRQ handler.
 */
void irq_handler(struct registers *regs)
{
	int irq = regs->int_no, ret;
	struct irq_action *action;

	/* interrupt from user mode : this is not a system call */
	if ((regs->cs & 3) == 3)
		regs->orig_ax = -1;

	/* enter interrupt context */
	local_irq_count++;

	/* update kernel statistics */
	kstat.irqs[irq]++;

	/* ack and handle interrupt irq */
	if (irq_desc[irq].handler && irq_desc[irq].handler->ack) {
		ret = irq_desc[irq].handler->ack(irq);
		if (ret == 0)
			for (action = irq_desc[irq].action; action != NULL; action = action->next)
				action->handler(regs, action->dev_id);
	}

	/* exit interrupt context */
	local_irq_count--;

	/* run bottom halves (if the interrupted code was not an interrupt handler or a bottom half) */
	if (bh_pending())
		do_bottom_half();
}

/*
 * Get IRQ list.
 */
size_t get_irq_list(char *page)
{
	struct irq_action *action;
	char *ptr = page;
	size_t i;

	/* print header */
	ptr += sprintf(ptr, "           CPU0       \n");

	/* for each irq */
	for (i = 0 ; i < NR_IRQS ; i++) {
		/* get action */
		action = irq_desc[i].action;
		if (!action)
			continue;

		/* print irq */
		ptr += sprintf(ptr, "%3d: %10u   %s", i, kstat.irqs[i], action->name);
		for (action = action->next; action != NULL; action = action->next)
			ptr += sprintf(ptr, ", %s", action->name);
		*ptr++ = '\n';
	}

	return ptr - page;
}

/*
 * Init PIC.
 */
static void init_8259A()
{
	outb(0x21, 0xFF);	/* mask all of 8259A-1 */
	outb(0xA1, 0xFF);	/* mask all of 8259A-2 */
	outb(0x20, 0x11);	/* ICW1: select 8259A-1 init */
	outb(0x21, 0x20);	/* ICW2: 8259A-1 IR0-7 mapped to 0x20-0x27 */
	outb(0x21, 0x04);	/* 8259A-1 (the master) has a slave on IR2 */
	outb(0x21, 0x01);	/* master expects normal EOI */
	outb(0xA0, 0x11);	/* ICW1: select 8259A-2 init */
	outb(0xA1, 0x20 + 8);	/* ICW2: 8259A-2 IR0-7 mapped to 0x28-0x2f */
	outb(0xA1, 0x02);	/* 8259A-2 is a slave on master's IR2 */
	outb(0xA1, 0x01);
	outb(0x21, 0x00);	/* restore master IRQ mask */
	outb(0xA1, 0x00);	/* restore slave IRQ mask */
}

/*
 * Mask an ack an interrupt.
 */
static int mask_and_ack_8259A(uint32_t irq)
{
	/* send reset signal to slave PIC (if irq > 7) */
	if (irq > 7)
		outb(0xA0, 0x20);

	/* send reset signal to master PIC */
	outb(0x20, 0x20);

	return 0;
}

/*
 * Disable an interrupt.
 */
void disable_8259A_irq(uint32_t irq)
{
	uint32_t mask = 1 << (irq & 7);

	if (irq & 8)
		outb(0xA1, inb(0xA1) | mask);
	else
		outb(0x21, inb(0x21) | mask);
}

/*
 * PIC irq type.
 */
static struct hw_interrupt_type i8259A_irq_type = {
	.name		= "XT-PIC",
	.ack		= mask_and_ack_8259A,
};

/*
 * Init interrupts.
 */
void init_irq()
{
	int i;

	/* init pic */
	init_8259A();

	for (i = 0; i < NR_IRQS; i++)
		irq_desc[i].handler = &i8259A_irq_type;

	/* init idt */
	init_idt();

	/* register page fault handler */
	register_exception_handler(14, page_fault_handler);
}
