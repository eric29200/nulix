#ifndef _X86_IDT_ARCH_H_
#define _X86_IDT_ARCH_H_

#include <stddef.h>

/* are system calls made with an interrupt ("int $0x80") ? */
#define HAS_SYSCALL_INTERRUPT	0

/*
 * Interrupt Descriptor Table entry.
 */
struct idt_entry {
	uint16_t	base_low;
	uint16_t	selector;
	uint8_t		zero;
	uint8_t		flags;
	uint16_t	base_high;
	uint32_t	base_upper;
	uint32_t	reserved;
} __attribute__((packed));

/*
 * Set the address of an entry.
 */
static inline void idt_set_address(struct idt_entry *entry, unsigned long base)
{
	entry->base_low = base & 0xFFFF;
	entry->base_high = (base >> 16) & 0xFFFF;
	entry->base_upper = base >> 32;
}

#endif
