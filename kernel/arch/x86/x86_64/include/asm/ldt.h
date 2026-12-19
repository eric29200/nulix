#ifndef _LDT_H_
#define _LDT_H_

#include <asm/segment.h>
#include <asm/descriptor.h>
#include <proc/task.h>

#define LDT_ENTRIES		8192
#define LDT_ENTRY_SIZE		8

/*
 * No Local Descriptor Table on x86_64.
 */
static inline int clone_ldt(struct mm_struct *src, struct mm_struct *dst)
{
	UNUSED(src);
	UNUSED(dst);
	return 0;
}

#endif
