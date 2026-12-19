#ifndef _X86_MM_CONTEXT_H_
#define _X86_MM_CONTEXT_H_

#include <asm/descriptor.h>
#include <stddef.h>

struct mm_struct;

/*
 * Architecture specific state of a memory structure.
 */
struct mm_context {
	struct desc_struct *		ldt;			/* Local Descriptor Table */
	size_t				ldt_size;		/* Local Descriptor Table size */
};

/* defined in arch/x86/i386/ldt.c */
int copy_mm_context(struct mm_struct *src, struct mm_struct *dst);
void destroy_mm_context(struct mm_struct *mm);

#endif
