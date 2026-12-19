#ifndef _X86_REGISTERS_H_
#define _X86_REGISTERS_H_

#include <stddef.h>

#define EFLAGS_IF		0x00000200	/* interrupts enabled */

#include <asm/registers_arch.h>

/*
 * Common code only uses registers through the following functions.
 */

/*
 * Was the processor in user mode ?
 */
static inline int user_mode(struct registers *regs)
{
	return (regs->cs & 3) == 3;
}

/*
 * Were interrupts enabled ?
 */
static inline int interrupts_enabled(struct registers *regs)
{
	return (regs->flags & EFLAGS_IF) != 0;
}

/*
 * Get/set instruction pointer.
 */
static inline unsigned long instruction_pointer(struct registers *regs)
{
	return regs->ip;
}

static inline void set_instruction_pointer(struct registers *regs, unsigned long ip)
{
	regs->ip = ip;
}

/*
 * Get/set user stack pointer.
 */
static inline unsigned long user_stack_pointer(struct registers *regs)
{
	return regs->sp;
}

static inline void set_user_stack_pointer(struct registers *regs, unsigned long sp)
{
	regs->sp = sp;
}

/*
 * Get/set the return value of a system call.
 */
static inline long syscall_return_value(struct registers *regs)
{
	return regs->ax;
}

static inline void set_syscall_return_value(struct registers *regs, long value)
{
	regs->ax = value;
}

/*
 * Enter a system call : save and return its number (ax is also the return value).
 */
static inline unsigned long syscall_enter(struct registers *regs)
{
	regs->orig_ax = regs->ax;
	return regs->orig_ax;
}

/*
 * Get current system call number (< 0 = not in a system call).
 */
static inline int syscall_number(struct registers *regs)
{
	return (int) regs->orig_ax;
}

/*
 * Execute the system call again on return to user mode ("int $0x80" and "syscall" instructions have 2 bytes).
 */
static inline void syscall_restart(struct registers *regs)
{
	regs->ax = regs->orig_ax;
	regs->ip -= 2;
}

#endif
