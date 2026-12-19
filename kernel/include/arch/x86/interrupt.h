#ifndef _X86_INTERRUPT_H_
#define _X86_INTERRUPT_H_

#include <asm/system.h>
#include <stddef.h>

#define NR_EXCEPTIONS		129
#define NR_IRQS			224

#define __save_flags(x)		__asm__ __volatile__("pushf ; pop %0":"=r" (x): :"memory")
#define __restore_flags(x)	__asm__ __volatile__("push %0 ; popf": :"r" (x):"memory", "cc")
#define irq_enable()		__asm__ __volatile__("sti": : :"memory")
#define irq_disable()		__asm__ __volatile__("cli": : :"memory")
#define irq_save(x)		do { __save_flags(x); irq_disable(); } while (0)
#define irq_restore(x)		__restore_flags(x)

/* exception and irq handlers */
void exception_handler(struct registers *regs);
void irq_handler(struct registers *regs);
void page_fault_handler(struct registers *regs);

/* exception handler registration */
void register_exception_handler(uint32_t n, void *handler);
void disable_8259A_irq(uint32_t irq);

/*
 * Were interrupts enabled, in flags saved by irq_save() ?
 */
static inline int irqs_enabled_flags(unsigned long flags)
{
	return (flags & EFLAGS_IF) != 0;
}

#endif
