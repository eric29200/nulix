#include <asm/segment.h>

.extern exception_handler
.extern irq_handler

/* offsets in struct registers */
#define REGS_IP				136
#define REGS_CS				144
#define REGS_FLAGS			152
#define REGS_SP				160
#define REGS_SS				168

#define THREAD_SIZE			16384
#define TASK_NEED_RESCHED		32		/* offset in struct task (checked in arch/x86/x86_64/process.c) */

#define SAVE_ALL				\
	cld					;\
	push %rdi				;\
	push %rsi				;\
	push %rdx				;\
	push %rcx				;\
	push %rax				;\
	push %r8				;\
	push %r9				;\
	push %r10				;\
	push %r11				;\
	push %rbx				;\
	push %rbp				;\
	push %r12				;\
	push %r13				;\
	push %r14				;\
	push %r15

#define RESTORE_ALL				\
	pop %r15				;\
	pop %r14				;\
	pop %r13				;\
	pop %r12				;\
	pop %rbp				;\
	pop %rbx				;\
	pop %r11				;\
	pop %r10				;\
	pop %r9					;\
	pop %r8					;\
	pop %rax				;\
	pop %rcx				;\
	pop %rdx				;\
	pop %rsi				;\
	pop %rdi

#define BUILD_EXCEPTION(num, name)		\
.globl name; name:				;\
	push $0					;\
	push $num				;\
	jmp common_exception

#define BUILD_EXCEPTION_ERR(num, name)		\
.globl name; name:				;\
	push $num				;\
	jmp common_exception

#define BUILD_IRQ(num, name)			\
.globl name; name:				;\
	push $0					;\
	push $num				;\
	jmp common_irq

.text

/*
 * System call entry (syscall instruction) : rcx = user rip, r11 = user rflags, interrupts are disabled.
 * Switch to kernel stack and build the same registers frame as an exception.
 */
.global syscall_entry
syscall_entry:
	mov %rsp, syscall_user_sp(%rip)
	mov syscall_kernel_sp(%rip), %rsp
	push $USER_DSEG				/* user stack segment */
	push syscall_user_sp(%rip)		/* user stack */
	push %r11				/* user flags */
	push $USER_CSEG				/* user code segment */
	push %rcx				/* user instruction pointer */
	push $0					/* error code */
	push $0x80				/* system call exception */

common_exception:
	SAVE_ALL
	mov %rsp, %rdi
	call exception_handler
	jmp return_from_interrupt

common_irq:
	SAVE_ALL
	mov %rsp, %rdi
	call irq_handler

return_from_interrupt:
	testb $3, REGS_CS(%rsp)			/* nested interrupt : no signal, no reschedule */
	jz 2f

	call sigpending				/* handle signals */
	test %eax, %eax
	jz 1f
	mov %rsp, %rdi
	call do_signal
1:
	mov %rsp, %rax				/* reschedule if needed */
	and $-THREAD_SIZE, %rax
	cmpl $0, TASK_NEED_RESCHED(%rax)
	je 2f
	call schedule
2:
	RESTORE_ALL
	add $16, %rsp				/* skip exception number and error code */
	iretq

/* build exceptions */
BUILD_EXCEPTION(0, exception0)
BUILD_EXCEPTION(1, exception1)
BUILD_EXCEPTION(2, exception2)
BUILD_EXCEPTION(3, exception3)
BUILD_EXCEPTION(4, exception4)
BUILD_EXCEPTION(5, exception5)
BUILD_EXCEPTION(6, exception6)
BUILD_EXCEPTION(7, exception7)
BUILD_EXCEPTION_ERR(8, exception8)
BUILD_EXCEPTION(9, exception9)
BUILD_EXCEPTION_ERR(10, exception10)
BUILD_EXCEPTION_ERR(11, exception11)
BUILD_EXCEPTION_ERR(12, exception12)
BUILD_EXCEPTION_ERR(13, exception13)
BUILD_EXCEPTION_ERR(14, exception14)
BUILD_EXCEPTION(15, exception15)
BUILD_EXCEPTION(16, exception16)
BUILD_EXCEPTION_ERR(17, exception17)
BUILD_EXCEPTION(18, exception18)
BUILD_EXCEPTION(19, exception19)
BUILD_EXCEPTION(20, exception20)
BUILD_EXCEPTION_ERR(21, exception21)
BUILD_EXCEPTION(22, exception22)
BUILD_EXCEPTION(23, exception23)
BUILD_EXCEPTION(24, exception24)
BUILD_EXCEPTION(25, exception25)
BUILD_EXCEPTION(26, exception26)
BUILD_EXCEPTION(27, exception27)
BUILD_EXCEPTION(28, exception28)
BUILD_EXCEPTION_ERR(29, exception29)
BUILD_EXCEPTION_ERR(30, exception30)
BUILD_EXCEPTION(31, exception31)

/* build irqs */
BUILD_IRQ(0, irq0)
BUILD_IRQ(1, irq1)
BUILD_IRQ(2, irq2)
BUILD_IRQ(3, irq3)
BUILD_IRQ(4, irq4)
BUILD_IRQ(5, irq5)
BUILD_IRQ(6, irq6)
BUILD_IRQ(7, irq7)
BUILD_IRQ(8, irq8)
BUILD_IRQ(9, irq9)
BUILD_IRQ(10, irq10)
BUILD_IRQ(11, irq11)
BUILD_IRQ(12, irq12)
BUILD_IRQ(13, irq13)
BUILD_IRQ(14, irq14)
BUILD_IRQ(15, irq15)

.global gdt_flush
gdt_flush:
	lgdt (%rdi)			/* load the gdt pointer */

	mov $KERNEL_DSEG, %eax		/* load data segment selectors */
	mov %eax, %ds
	mov %eax, %es
	mov %eax, %fs
	mov %eax, %gs
	mov %eax, %ss

	pop %rax			/* far return to load code segment */
	push $KERNEL_CSEG
	push %rax
	lretq

.global tss_flush
tss_flush:
	ltr %di				/* load the tss structure */
	ret

.global idt_flush
idt_flush:
	lidt (%rdi)			/* load the idt pointer */
	ret

/*
 * Switch tasks : scheduler_do_switch(unsigned long *current_sp, unsigned long next_sp).
 * Registers are saved in struct task_registers (see arch/x86/x86_64/process.c).
 */
.global scheduler_do_switch
scheduler_do_switch:
	pushfq
	cli
	push %rbp
	push %rbx
	push %r12
	push %r13
	push %r14
	push %r15
	push %rdi

	mov %rsp, (%rdi)		/* save current task's kernel stack */
	mov %rsi, %rsp			/* load next task's kernel stack */

	pop %rdi
	pop %r15
	pop %r14
	pop %r13
	pop %r12
	pop %rbx
	pop %rbp
	popfq
	ret

/*
 * Go to user mode : return_user_mode(struct registers *regs).
 */
.global return_user_mode
return_user_mode:
	cli

	push REGS_SS(%rdi)
	push REGS_SP(%rdi)
	push REGS_FLAGS(%rdi)
	push REGS_CS(%rdi)
	push REGS_IP(%rdi)

	mov 0(%rdi), %r15
	mov 8(%rdi), %r14
	mov 16(%rdi), %r13
	mov 24(%rdi), %r12
	mov 32(%rdi), %rbp
	mov 40(%rdi), %rbx
	mov 48(%rdi), %r11
	mov 56(%rdi), %r10
	mov 64(%rdi), %r9
	mov 72(%rdi), %r8
	mov 80(%rdi), %rax
	mov 88(%rdi), %rcx
	mov 96(%rdi), %rdx
	mov 104(%rdi), %rsi
	mov 112(%rdi), %rdi

	iretq

/*
 * Copy memory from/to user space : __copy_user(void *to, const void *from, unsigned long n).
 * On fault, page fault handler jumps to __copy_user_fault.
 */
.global __copy_user
__copy_user:
	cld
	mov %rdx, %rcx
	shr $3, %rcx
	rep movsq
	mov %rdx, %rcx
	and $7, %rcx
	rep movsb
	xor %eax, %eax
	ret

.global __copy_user_fault
__copy_user_fault:
	mov %rdx, %rax
	ret

.bss
.align 8
.global syscall_kernel_sp
syscall_kernel_sp:			/* kernel stack of current task (set by load_tss()) */
	.skip 8
syscall_user_sp:			/* user stack, at system call entry */
	.skip 8

.section .note.GNU-stack, "", @progbits
