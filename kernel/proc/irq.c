#include <interrupt.h>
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
 * Handle an IRQ (called by the architecture, with interrupts disabled).
 */
void do_irq(uint32_t irq, struct registers *regs)
{
	struct irq_action *action;
	int ret;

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
