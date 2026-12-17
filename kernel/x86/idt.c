#include <x86/idt.h>
#include <x86/io.h>
#include <stddef.h>
#include <string.h>

#define IDT_KERNEL_GATE		0x8E		/* ring 0 only */
#define IDT_USER_GATE		0xEE		/* ring 3 also */

static struct idt_entry idt_entries[256];
static struct idt_ptr idt_ptr;

extern void idt_flush(unsigned long);

/*
 * Set interrupt entry.
 */
static void idt_set_gate(uint32_t num, unsigned long base, uint16_t selector, uint8_t flags)
{
	idt_entries[num].base_low = base & 0xFFFF;
	idt_entries[num].base_high = (base >> 16) & 0xFFFF;
#ifdef __x86_64__
	idt_entries[num].base_upper = base >> 32;
#endif
	idt_entries[num].selector = selector;
	idt_entries[num].zero = 0;
	idt_entries[num].flags = flags;
}

/*
 * Init Interrupt Descriptor Table.
 */
void init_idt()
{
	idt_ptr.limit = sizeof(struct idt_entry) * 256 - 1;
	idt_ptr.base = (unsigned long) &idt_entries;

	/* memzero idt entries */
	memset(&idt_entries, 0, sizeof(struct idt_entry) * 256);

	/* setup x86 exceptions */
	idt_set_gate(0, (unsigned long) exception0, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(1, (unsigned long) exception1, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(2, (unsigned long) exception2, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(3, (unsigned long) exception3, 0x08, IDT_USER_GATE);		/* breakpoint exception */
	idt_set_gate(4, (unsigned long) exception4, 0x08, IDT_USER_GATE);		/* overflow exception */
	idt_set_gate(5, (unsigned long) exception5, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(6, (unsigned long) exception6, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(7, (unsigned long) exception7, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(8, (unsigned long) exception8, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(9, (unsigned long) exception9, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(10, (unsigned long) exception10, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(11, (unsigned long) exception11, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(12, (unsigned long) exception12, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(13, (unsigned long) exception13, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(14, (unsigned long) exception14, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(15, (unsigned long) exception15, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(16, (unsigned long) exception16, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(17, (unsigned long) exception17, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(18, (unsigned long) exception18, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(19, (unsigned long) exception19, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(20, (unsigned long) exception20, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(21, (unsigned long) exception21, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(22, (unsigned long) exception22, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(23, (unsigned long) exception23, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(24, (unsigned long) exception24, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(25, (unsigned long) exception25, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(26, (unsigned long) exception26, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(27, (unsigned long) exception27, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(28, (unsigned long) exception28, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(29, (unsigned long) exception29, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(30, (unsigned long) exception30, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(31, (unsigned long) exception31, 0x08, IDT_KERNEL_GATE);
#ifndef __x86_64__
	idt_set_gate(128, (unsigned long) exception128, 0x08, IDT_USER_GATE);		/* system call exception */
#endif

	/* setup irqs */
	idt_set_gate(32, (unsigned long) irq0, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(33, (unsigned long) irq1, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(34, (unsigned long) irq2, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(35, (unsigned long) irq3, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(36, (unsigned long) irq4, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(37, (unsigned long) irq5, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(38, (unsigned long) irq6, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(39, (unsigned long) irq7, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(40, (unsigned long) irq8, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(41, (unsigned long) irq9, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(42, (unsigned long) irq10, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(43, (unsigned long) irq11, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(44, (unsigned long) irq12, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(45, (unsigned long) irq13, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(46, (unsigned long) irq14, 0x08, IDT_KERNEL_GATE);
	idt_set_gate(47, (unsigned long) irq15, 0x08, IDT_KERNEL_GATE);

	/* flush idt entries */
	idt_flush((unsigned long) &idt_ptr);
}
