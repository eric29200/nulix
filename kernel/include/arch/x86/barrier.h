#ifndef _X86_BARRIER_H_
#define _X86_BARRIER_H_

/* compiler barrier */
#define barrier()		__asm__ __volatile__("": : :"memory")

/* write barrier, before telling a device to read memory : x86 processors don't reorder writes */
#define wmb()			barrier()

#endif
