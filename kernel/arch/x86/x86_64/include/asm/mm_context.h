#ifndef _X86_MM_CONTEXT_H_
#define _X86_MM_CONTEXT_H_

#include <asm/descriptor.h>
#include <stddef.h>

struct mm_struct;

/*
 * Architecture specific state of a memory structure.
 */
struct mm_context {
};

/* no Local Descriptor Table on x86_64 */
static inline int copy_mm_context(struct mm_struct *src, struct mm_struct *dst)
{
	UNUSED(src);
	UNUSED(dst);
	return 0;
}

static inline void destroy_mm_context(struct mm_struct *mm)
{
	UNUSED(mm);
}

#endif
