#ifndef _X86_THREAD_H_
#define _X86_THREAD_H_

#include <asm/descriptor.h>
#include <asm/fpu.h>

/*
 * Architecture specific state of a task.
 */
struct arch_thread {
	struct desc_struct		tls;			/* Thread Local Storage address */
	union fpu_state			fpu;			/* saved fpu/sse registers */
};

#endif
