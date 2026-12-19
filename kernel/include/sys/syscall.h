#ifndef _SYSCALL_H_
#define _SYSCALL_H_

#include <asm/unistd.h>
#include <asm/system.h>
#include <stddef.h>

typedef long (*syscall_f)(unsigned long nr, ...);

/* defined by the architecture */
extern const void *syscalls[];
extern const size_t nr_syscalls;

void init_syscall();
void syscall_handler(struct registers *regs);

#endif
