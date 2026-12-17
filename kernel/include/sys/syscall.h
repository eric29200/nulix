#ifndef _SYSCALL_H_
#define _SYSCALL_H_

#include <x86/unistd.h>
#include <x86/system.h>
#include <stddef.h>

typedef long (*syscall_f)(unsigned long nr, ...);

/* defined in x86/syscall_*.c */
extern const void *syscalls[];
extern const size_t nr_syscalls;

void init_syscall();
void syscall_handler(struct registers *regs);

#endif
