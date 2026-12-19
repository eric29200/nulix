#ifndef _INTERRUPT_H_
#define _INTERRUPT_H_

/*
 * Architecture header defines :
 *   - NR_IRQS
 *   - irq_enable(), irq_disable(), irq_save(), irq_restore(), __save_flags() and irqs_enabled_flags()
 */
#include <asm/interrupt.h>
#include <stddef.h>

#define SA_SHIRQ		0x04000000

/*
 * Interrupt controller descriptor.
 */
struct hw_interrupt_type {
	const char *			name;
	int				(*ack)(uint32_t);
};

/*
 * IRQ action.
 */
struct irq_action {
	void 				(*handler)(struct registers *, void *);
	uint32_t			flags;
	const char *			name;
	void *				dev_id;
	struct irq_action *		next;
};

/*
 * IRQ descriptor.
 */
typedef struct {
	struct hw_interrupt_type *	handler;
	struct irq_action *		action;
} irq_desc_t;

extern irq_desc_t irq_desc[NR_IRQS];

int request_irq(uint32_t irq, void *handler, uint32_t flags, const char *devname, void *dev_id);
void free_irq(uint32_t irq, void *dev_id);
size_t get_irq_list(char *page);
void do_irq(uint32_t irq, struct registers *regs);

/* defined by the architecture */
void init_irq();

/*
 * Are interrupts disabled ?
 */
static inline int irqs_disabled()
{
	unsigned long flags;

	__save_flags(flags);
	return !irqs_enabled_flags(flags);
}

#endif
