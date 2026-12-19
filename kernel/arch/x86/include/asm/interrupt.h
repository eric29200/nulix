#ifndef _INTERRUPT_H_
#define _INTERRUPT_H_

#include <asm/system.h>
#include <lib/list.h>
#include <stddef.h>

#define NR_EXCEPTIONS		129
#define NR_IRQS			224
#define SA_SHIRQ		0x04000000

#define __save_flags(x)		__asm__ __volatile__("pushf ; pop %0":"=r" (x): :"memory")
#define __restore_flags(x)	__asm__ __volatile__("push %0 ; popf": :"r" (x):"memory", "cc")
#define irq_enable()		__asm__ __volatile__("sti": : :"memory")
#define irq_disable()		__asm__ __volatile__("cli": : :"memory")
#define irq_save(x)		do { __save_flags(x); irq_disable(); } while (0)
#define irq_restore(x)		__restore_flags(x)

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

/* exception and irq handlers */
void exception_handler(struct registers *regs);
void irq_handler(struct registers *regs);
void page_fault_handler(struct registers *regs);

/* IRQ handler registration */
void register_exception_handler(uint32_t n, void *handler);
int request_irq(uint32_t irq, void *handler, uint32_t flags, const char *devname, void *dev_id);
void free_irq(uint32_t irq, void *dev_id);
size_t get_irq_list(char *page);
void init_irq();
void disable_8259A_irq(uint32_t irq);

/*
 * Are interrupts disabled ?
 */
static inline int irqs_disabled()
{
	unsigned long flags;

	__save_flags(flags);
	return !(flags & EFLAGS_IF);
}

#endif
