#ifndef _X86_THREAD_H_
#define _X86_THREAD_H_

#include <asm/descriptor.h>
#include <asm/fpu.h>

/*
 * Architecture specific state of a task.
 */
struct arch_thread {
	unsigned long			fs_base;		/* fs segment base address (Thread Local Storage) */
	unsigned long			gs_base;		/* gs segment base address */
	union fpu_state			fpu;			/* saved fpu/sse registers */
};

#endif
