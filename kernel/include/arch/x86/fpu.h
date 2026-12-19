#ifndef _FPU_H_
#define _FPU_H_

#include <stddef.h>
#include <asm/fpu_arch.h>

/*
 * x87 registers state, legacy FNSAVE format (CPUs without FXSR, 108 bytes).
 */
struct fsave_struct {
	uint32_t			cwd;
	uint32_t			swd;
	uint32_t			twd;
	uint32_t			fip;
	uint32_t			fcs;
	uint32_t			foo;
	uint32_t			fos;
	uint32_t			st_space[20];
} __attribute__((packed));

/*
 * Saved FPU state of a task.
 */
union fpu_state {
	struct fsave_struct		fsave;
	struct fxsave_struct		fxsave;
} __attribute__((aligned(16)));

/*
 * Declare a FPU state on the kernel stack : the stack is not 16 bytes aligned, so the compiler can't honor
 * the alignment of union fpu_state (and fxsave/fxrstor fault on unaligned memory).
 */
#define DECLARE_FPU_STATE(name)										\
	char name##_buf[sizeof(union fpu_state) + 15];							\
	union fpu_state *name = (union fpu_state *) (((unsigned long) name##_buf + 15) & ~15UL)

void init_fpu();
void fpu_save(union fpu_state *state);
void fpu_restore(union fpu_state *state);
void fpu_restore_user(union fpu_state *state);
void fpu_init_state(union fpu_state *state);
void fpu_reset();

#endif
